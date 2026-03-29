#pragma once
#include "CompetitionServer.h"
#include "TargetSelector.h"
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include "../communication/gcs/GCSMessageHandler.h"
#include <thread>
#include <atomic>
#include <mutex>
#include <map>
#include <set>
#include <chrono>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <ctime>

struct CompetitionConfig {
    std::string server_host  = "127.0.0.1";
    int         server_port  = 5000;
    int         team_number  = 0;
    std::string username;
    std::string password;
    double      telemetry_hz = 2.0;
    double      lock_time_s  = 4.0;
    double      max_distance_m     = 200.0;
    double      prediction_sec     = 3.0;
    double      min_angle_change   = 15.0;
    double      goto_interval_sec  = 1.0;
    TargetWeights weights;
};

class CompetitionLoop {
public:
    CompetitionLoop(EventBus& bus, const CompetitionConfig& cfg)
        : bus_(bus), cfg_(cfg), running_(false)
    {
        server_ = std::make_unique<CompetitionServer>(
            cfg_.server_host, cfg_.server_port,
            cfg_.team_number, cfg_.username, cfg_.password);

        selector_ = std::make_unique<TargetSelector>();
        selector_->max_distance_m = cfg_.max_distance_m;
        selector_->weights = cfg_.weights;

        bus_.subscribe<PositionEvent>([this](const PositionEvent& e) {
            std::lock_guard<std::mutex> lk(mtx_);
            my_lat_ = e.latitude; my_lon_ = e.longitude; my_alt_ = e.altitude;
        });
        bus_.subscribe<AttitudeEvent>([this](const AttitudeEvent& e) {
            std::lock_guard<std::mutex> lk(mtx_);
            my_heading_ = e.yaw; my_pitch_ = e.pitch; my_roll_ = e.roll;
        });
        bus_.subscribe<RawGpsEvent>([this](const RawGpsEvent& e) {
            std::lock_guard<std::mutex> lk(mtx_);
            my_speed_ = e.velocity_m_s;
        });
        bus_.subscribe<BatteryEvent>([this](const BatteryEvent& e) {
            std::lock_guard<std::mutex> lk(mtx_);
            my_battery_ = e.remaining_percent;
        });

        std::cout << "[Competition] Hazir. Takim: " << cfg_.team_number
                  << " | Kilit suresi: " << cfg_.lock_time_s << "sn"
                  << " | Prediction: " << cfg_.prediction_sec << "sn"
                  << " | Min aci: " << cfg_.min_angle_change << " derece\n";
    }

    ~CompetitionLoop() { stop(); }

    void start() {
        if (running_) return;
        running_ = true;
        tracked_teams_.clear();
        current_track_elapsed_ = 0;
        current_target_ = 0;
        tele_thread_ = std::thread([this]{ telemetryLoop(); });
        sel_thread_  = std::thread([this]{ selectorLoop(); });
        std::cout << "[Competition] Baslatildi!\n";
    }

    void stop() {
        if (!running_) return;
        running_ = false;
        if (gcsMessageHandler) {
            nlohmann::json cj;
            cj["active"] = false;
            cj["rival_count"] = 0;
            cj["rivals"] = nlohmann::json::array();
            cj["tracked_teams"] = nlohmann::json::array();
            gcsMessageHandler->setCompetitionData(cj);
        }
        if (tele_thread_.joinable()) tele_thread_.join();
        if (sel_thread_.joinable())  sel_thread_.join();
        std::cout << "[Competition] Durduruldu.\n";
    }

    bool isRunning() const { return running_; }
    CompetitionServer* getServer() { return server_.get(); }
    GCSMessageHandler* gcsMessageHandler = nullptr;

private:
    EventBus& bus_;
    CompetitionConfig cfg_;
    std::atomic<bool> running_;

    std::unique_ptr<CompetitionServer> server_;
    std::unique_ptr<TargetSelector>    selector_;

    std::mutex mtx_;
    double my_lat_=0, my_lon_=0, my_alt_=0;
    double my_heading_=0, my_pitch_=0, my_roll_=0;
    double my_speed_=0, my_battery_=0;

    int current_target_ = 0;
    double current_track_elapsed_ = 0;
    std::set<int> tracked_teams_;
    std::thread tele_thread_, sel_thread_;

    uint64_t last_goto_cache_version_ = 0;
    double last_goto_bearing_ = -1.0;
    std::chrono::steady_clock::time_point last_goto_time_{};

    void predictPosition(const RivalUAV& r, double dt,
                         double& out_lat, double& out_lon, double& out_alt) {
        double hdg_rad = GeoUtils::degToRad(r.iha_yonelme);
        double d_north = r.iha_hiz * std::cos(hdg_rad) * dt;
        double d_east  = r.iha_hiz * std::sin(hdg_rad) * dt;
        out_lat = r.iha_enlem  + d_north / 111320.0;
        out_lon = r.iha_boylam + d_east  / (111320.0 * std::cos(GeoUtils::degToRad(r.iha_enlem)));
        out_alt = r.iha_irtifa;
    }

    bool shouldSendGoto(double new_bearing, uint64_t current_cache_ver) {
        if (current_cache_ver == last_goto_cache_version_)
            return false;

        auto now = std::chrono::steady_clock::now();
        double since_last = std::chrono::duration<double>(now - last_goto_time_).count();
        if (since_last < cfg_.goto_interval_sec)
            return false;

        if (last_goto_bearing_ >= 0) {
            double diff = GeoUtils::headingDiff(last_goto_bearing_, new_bearing);
            if (diff < cfg_.min_angle_change)
                return false;
        }

        return true;
    }

    void sendGoto(double lat, double lon, double alt, double bearing, uint64_t cache_ver) {
        bus_.publish(GoToRequestEvent{lat, lon, alt});
        last_goto_cache_version_ = cache_ver;
        last_goto_bearing_ = bearing;
        last_goto_time_ = std::chrono::steady_clock::now();
    }

    void telemetryLoop() {
        int interval_ms = (int)(1000.0 / cfg_.telemetry_hz);

        while (running_) {
            if (server_->login()) break;
            std::cerr << "[Competition] Sunucu girisi basarisiz, 2sn sonra tekrar...\n";
            for (int i = 0; i < 20 && running_; i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!running_) return;

        auto st = server_->getServerTime();
        auto hss = server_->getHSSZones();
        selector_->setHSSZones(hss);
        auto qr = server_->getQRKoordinat();

        while (running_) {
            CompetitionTelemetryPacket p;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                p.takim_numarasi = cfg_.team_number;
                p.iha_enlem   = my_lat_;
                p.iha_boylam  = my_lon_;
                p.iha_irtifa  = my_alt_;
                p.iha_dikilme = my_pitch_;
                p.iha_yonelme = my_heading_;
                p.iha_yatis   = my_roll_;
                p.iha_hiz     = my_speed_;
                p.iha_batarya = my_battery_;
                p.iha_otonom  = 1;
                p.gps_saati   = makeGpsSaati();
            }

            server_->sendTelemetry(p);
            std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
        }
    }

    void selectorLoop() {
        for (int i = 0; i < 30 && running_; i++)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));

        while (running_) {
            auto rivals = server_->getCachedRivals();

            double lat, lon, alt, hdg, spd;
            { std::lock_guard<std::mutex> lk(mtx_);
              lat=my_lat_; lon=my_lon_; alt=my_alt_; hdg=my_heading_; spd=my_speed_; }

            if (rivals.empty()) {
                sendGcsUpdate(rivals, lat, lon, TargetResult{});
                std::this_thread::sleep_for(std::chrono::milliseconds(1000));
                continue;
            }

            auto result = selector_->select(lat, lon, alt, hdg, spd, rivals);
            sendGcsUpdate(rivals, lat, lon, result);

            if (result.found) {
                current_target_ = result.best.rival.takim_numarasi;
                current_track_elapsed_ = 0;

                std::cout << "[Hedef] Secildi: T" << current_target_
                          << " | " << (int)result.best.distance_m << "m"
                          << " | Puan: " << result.best.score << "\n";

                last_goto_cache_version_ = 0;
                last_goto_bearing_ = -1.0;

                double pred_lat, pred_lon, pred_alt;
                predictPosition(result.best.rival, cfg_.prediction_sec,
                               pred_lat, pred_lon, pred_alt);

                double brng = GeoUtils::bearing(lat, lon, pred_lat, pred_lon);
                sendGoto(pred_lat, pred_lon, pred_alt, brng,
                        server_->getCacheVersion());

                auto t0 = std::chrono::steady_clock::now();
                bool lock_completed = false;

                while (running_) {
                    double elapsed = std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - t0).count();
                    current_track_elapsed_ = elapsed;

                    if (elapsed >= cfg_.lock_time_s) {
                        lock_completed = true;
                        std::cout << "[KILIT] T" << current_target_
                                  << " " << cfg_.lock_time_s << "sn takip TAMAMLANDI!\n";
                        break;
                    }

                    auto fresh = server_->getCachedRivals();
                    uint64_t cache_ver = server_->getCacheVersion();
                    bool found_target = false;

                    for (auto& r : fresh) {
                        if (r.takim_numarasi == current_target_) {
                            found_target = true;

                            predictPosition(r, cfg_.prediction_sec,
                                           pred_lat, pred_lon, pred_alt);

                            { std::lock_guard<std::mutex> lk(mtx_);
                              lat=my_lat_; lon=my_lon_; }
                            double new_brng = GeoUtils::bearing(lat, lon,
                                                                pred_lat, pred_lon);

                            if (shouldSendGoto(new_brng, cache_ver)) {
                                sendGoto(pred_lat, pred_lon, pred_alt,
                                        new_brng, cache_ver);
                            }
                            break;
                        }
                    }

                    if (!found_target) {
                        std::cout << "[Hedef] T" << current_target_
                                  << " kayboldu, yeni hedef araniyor\n";
                        break;
                    }

                    { std::lock_guard<std::mutex> lk(mtx_);
                      lat=my_lat_; lon=my_lon_; alt=my_alt_; hdg=my_heading_; spd=my_speed_; }

                    sendGcsUpdate(fresh, lat, lon, result);

                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                }

                if (lock_completed) {
                    tracked_teams_.insert(current_target_);
                    selector_->markTracked(current_target_);

                    auto now = std::chrono::system_clock::now();
                    auto t = std::chrono::system_clock::to_time_t(now);
                    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        now.time_since_epoch()).count() % 1000;
                    auto* gm = std::gmtime(&t);

                    server_->reportLock(gm->tm_hour, gm->tm_min,
                                       gm->tm_sec, (int)ms, 1);

                    std::cout << "[Tracked] T" << current_target_
                              << " tamamlandi. Toplam: "
                              << tracked_teams_.size()
                              << " | reportLock gonderildi\n";
                }

                current_track_elapsed_ = 0;
                current_target_ = 0;

            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        }
    }

    void sendGcsUpdate(const std::vector<RivalUAV>& rivals,
                       double lat, double lon,
                       const TargetResult& result)
    {
        if (!gcsMessageHandler) return;

        nlohmann::json cj;
        cj["active"] = true;
        cj["rival_count"] = (int)rivals.size();
        cj["current_target"] = current_target_;
        cj["track_elapsed"] = current_track_elapsed_;
        cj["lock_time"] = cfg_.lock_time_s;

        nlohmann::json tarr = nlohmann::json::array();
        for (int t : tracked_teams_) tarr.push_back(t);
        cj["tracked_teams"] = tarr;

        auto& scored = result.all_scored;

        nlohmann::json rarr = nlohmann::json::array();
        for (auto& r : rivals) {
            double d = GeoUtils::haversine(lat, lon, r.iha_enlem, r.iha_boylam);
            nlohmann::json rj;
            rj["team"] = r.takim_numarasi;
            rj["isim"] = r.isim;
            rj["lat"]  = r.iha_enlem;
            rj["lon"]  = r.iha_boylam;
            rj["alt"]  = r.iha_irtifa;
            rj["hdg"]  = r.iha_yonelme;
            rj["spd"]  = r.iha_hiz;
            rj["dist"] = (int)d;
            rj["selected"] = (r.takim_numarasi == current_target_);
            rj["tracked"] = (tracked_teams_.count(r.takim_numarasi) > 0);
            rj["score"] = 0;
            for (auto& s : scored) {
                if (s.rival.takim_numarasi == r.takim_numarasi) {
                    rj["score"] = (int)(s.score * 100);
                    break;
                }
            }
            rarr.push_back(rj);
        }
        cj["rivals"] = rarr;

        if (result.found) {
            cj["best_team"]  = result.best.rival.takim_numarasi;
            cj["best_isim"]  = result.best.rival.isim;
            cj["best_score"] = (int)(result.best.score * 100);
            cj["best_dist"]  = (int)result.best.distance_m;
        }
        gcsMessageHandler->setCompetitionData(cj);
    }

    nlohmann::json makeGpsSaati() {
        auto now = std::chrono::system_clock::now();
        auto t = std::chrono::system_clock::to_time_t(now);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            now.time_since_epoch()).count() % 1000;
        auto* gm = std::gmtime(&t);
        return {
            {"saat", gm->tm_hour},
            {"dakika", gm->tm_min},
            {"saniye", gm->tm_sec},
            {"milisaniye", (int)ms}
        };
    }
};