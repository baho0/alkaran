#pragma once
#include "CompetitionServer.h"
#include "TargetSelector.h"
#include "KamikazeMission.h"
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include "../communication/gcs/GCSMessageHandler.h"
#include "../vision/MockDetector.h"
#include "../vision/LockTracker.h"
#include "../vision/QRKamikazeDetector.h"   // ← EKLENDI: gercek kamera (Jetson)
#include "../vision/MockQRDetector.h"        // ← EKLENDI: SITL (kamera yok)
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
    std::string server_host      = "127.0.0.1";
    int         server_port      = 5000;
    int         team_number      = 0;
    std::string username;
    std::string password;
    double      telemetry_hz     = 2.0;
    double      lock_time_s      = 4.0;
    double      max_distance_m   = 200.0;
    double      prediction_sec   = 3.0;
    double      min_angle_change = 15.0;
    double      goto_interval_sec= 1.0;
    double      match_duration_s = 900.0;
    double      hss_safe_margin_m= 50.0;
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
        selector_->weights        = cfg_.weights;

        lockTracker_  = std::make_unique<LockTracker>(bus_, cfg_.lock_time_s);
        mockDetector_ = std::make_unique<MockDetector>(bus_);
        kamikaze_     = std::make_unique<KamikazeMission>(bus_, server_.get());

        // ── EKLENDI: QR detector olustur (SITL=mock / gercek=kamera) ──
#ifdef USE_REAL_CAMERA
        qrDetector_ = std::make_unique<QRKamikazeDetector>(bus_, QRKamikazeDetector::Config{});
#else
        qrDetector_ = std::make_unique<MockQRDetector>(bus_);
#endif

        // Mod degisikligi: GCS'den "kamikaze" veya "air_combat" gelirse
        // hangi gorevin aktif olacagini ayarla. Ikisi de ayni musabakada
        // calisabilir (sartname §6.2: "Bu iki gorev birbirinden ayri yarisma
        // kategorisi degildir") ama AYNI ANDA hava-hava hedef secimi VE
        // kamikaze dalisi yapmak guvensiz — bir hareket emri kazanacaktir
        // (digerini eziyor). Bu yuzden bir musabaka turu icinde kullanici
        // istedigi an gecis yapabilsin.
        bus_.subscribe<MissionModeChangeEvent>([this](const MissionModeChangeEvent& e){
            mission_mode_ = e.mode;
            std::cout << "[Competition] Mode degisti -> "
                      << (e.mode == MissionMode::KAMIKAZE ? "KAMIKAZE" : "AIR_COMBAT")
                      << "\n";
            if (e.mode == MissionMode::KAMIKAZE) {
                // Hava-hava takibini durdur — selectorLoop kontrolu yapacak
                if (mockDetector_) mockDetector_->setTarget(0);
                if (lockTracker_)  lockTracker_->reset();
            }
        });

        // ── EKLENDI: gercek kamerada detector'i faz-bazli ac/kapa ──
        // KamikazeMission DIVE'a girince QRKamikazeDetector'i aktif et,
        // RECOVERY/DONE'da kapat. Boylece Jetson bos yere yorulmaz ve
        // kamikaze disinda yanlis QR tespiti olmaz. Mock'ta etkisiz.
        bus_.subscribe<KamikazeDiveStartedEvent>([this](const KamikazeDiveStartedEvent&){
#ifdef USE_REAL_CAMERA
            if (qrDetector_) qrDetector_->setActive(true);
#endif
        });
        bus_.subscribe<KamikazeRecoveryEvent>([this](const KamikazeRecoveryEvent&){
#ifdef USE_REAL_CAMERA
            if (qrDetector_) qrDetector_->setActive(false);
#endif
        });

        bus_.subscribe<LockCompleteEvent>([this](const LockCompleteEvent& e){
            std::lock_guard<std::mutex> lk(mtx_);
            vision_locked_     = true;
            last_lock_team_id_ = e.target_team_id;
            last_lock_cx_      = e.cx;
            last_lock_cy_      = e.cy;
            last_lock_w_       = e.w;
            last_lock_h_       = e.h;
        });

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
        bus_.subscribe<FlightModeEvent>([this](const FlightModeEvent& e) {
            std::lock_guard<std::mutex> lk(mtx_);
            bool is_auto = (e.mode == "Mission" || e.mode == "Offboard");
            if (was_autonomous_ && !is_auto) {
                manual_mode_count_++;
                // G — Şartname 6.1.7: Bir müsabakada manuel mod geçiş limiti 3.
                // Limit aşıldığında her geçiş için -10 ceza puanı uygulanıyor.
                // Pilotun anlık olarak farkında olabilmesi için kritik uyarı.
                if (manual_mode_count_ == 3) {
                    std::cout << "[UYARI] *** MANUEL MOD LIMITI 3'E ULASTI! ***"
                              << " Sonraki her gecis -10 puan!\n";
                } else if (manual_mode_count_ > 3) {
                    std::cout << "[UYARI] *** MANUEL MOD #" << manual_mode_count_
                              << " — bu gecis -10 puan! ***\n";
                }
            }
            was_autonomous_      = is_auto;
            current_flight_mode_ = e.mode;
        });

        std::cout << "[Competition] Hazir. Takim: " << cfg_.team_number
                  << " | Kilit: "    << cfg_.lock_time_s   << "sn"
                  << " | Musabaka: " << cfg_.match_duration_s / 60.0 << "dk"
                  << " | HSS margin: " << cfg_.hss_safe_margin_m << "m\n";
    }

    ~CompetitionLoop() { stop(); }

    void start() {
        if (running_) return;
        running_              = true;
        tracked_teams_.clear();
        current_track_elapsed_= 0;
        current_target_       = 0;
        manual_mode_count_    = 0;
        autonomous_elapsed_s_ = 0.0;
        was_autonomous_       = false;
        vision_locked_        = false;
        hss_evading_             = false;
        hss_in_zone_ms_          = 0;
        hss_total_ms_            = 0;        // ← EKLENDI
        hss_total_before_enter_  = 0;        // ← EKLENDI
        evade_goto_sent_         = false;    // ← EKLENDI: yeni oturumda evade flag sıfır
        current_kilitlenme_      = 0;        // ← EKLENDI
        match_start_time_     = std::chrono::steady_clock::now();

        // Yeni musabaka: kamikaze 1 kez kosulu icin sifirla. mission_mode_
        // kullanicinin son secimini koruyabilir (varsayilan AIR_COMBAT).
        if (kamikaze_)       kamikaze_->resetForNewMatch();

        // GCS HUD'ını hemen sıfırla — yoksa önceki oturumun değerleri
        // ilk telemetri paketine kadar ekranda kalıyor.
        if (gcsMessageHandler) {
            // Yeni oturumda uyarı bayraklarını da temizle
            autonomy_warned_low_      = false;
            autonomy_warned_critical_ = false;

            nlohmann::json cj;
            cj["active"]            = true;
            cj["rival_count"]       = 0;
            cj["rivals"]            = nlohmann::json::array();
            cj["tracked_teams"]     = nlohmann::json::array();
            cj["hss_evading"]       = false;
            cj["hss_in_zone_s"]     = 0.0;
            cj["hss_total_s"]       = 0.0;  // ← Yeni oturum: toplam sıfır
            cj["match_elapsed"]     = 0.0;
            cj["match_duration"]    = cfg_.match_duration_s;
            cj["manual_count"]      = 0;
            cj["manual_warning"]    = false;       // G — HUD bayrağı (yeni oturum)
            cj["autonomy_pct"]      = 100.0;
            cj["autonomy_warning"]  = false;       // H
            cj["autonomy_critical"] = false;       // H
            gcsMessageHandler->setCompetitionData(cj);
        }

        tele_thread_ = std::thread([this]{ telemetryLoop(); });
        sel_thread_  = std::thread([this]{ selectorLoop(); });
        std::cout << "[Competition] Baslatildi!\n";
    }

    void stop() {
        if (!running_) return;
        running_ = false;
        mockDetector_->stop();
        if (qrDetector_) qrDetector_->stop();   // ← EKLENDI
        if (kamikaze_) kamikaze_->stop();
        if (gcsMessageHandler) {
            nlohmann::json cj;
            cj["active"]            = false;
            cj["rival_count"]       = 0;
            cj["rivals"]            = nlohmann::json::array();
            cj["tracked_teams"]     = nlohmann::json::array();
            cj["hss_evading"]       = false;
            cj["hss_in_zone_s"]     = 0.0;
            cj["hss_total_s"]       = 0.0;   // ← HUD'ı temizle (iç sayac zaten next start()'ta sıfırlanıyor)
            cj["manual_warning"]    = false; // G — HUD bayrağı temizle
            cj["autonomy_warning"]  = false; // H
            cj["autonomy_critical"] = false; // H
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
    EventBus&         bus_;
    CompetitionConfig cfg_;
    std::atomic<bool> running_;

    std::unique_ptr<CompetitionServer> server_;
    std::unique_ptr<TargetSelector>    selector_;
    std::unique_ptr<MockDetector>      mockDetector_;
    std::unique_ptr<LockTracker>       lockTracker_;
    std::unique_ptr<KamikazeMission>   kamikaze_;

    // ← EKLENDI: QR detector (SITL/gercek). Derleme bayragiyla tip secilir.
#ifdef USE_REAL_CAMERA
    std::unique_ptr<QRKamikazeDetector> qrDetector_;
#else
    std::unique_ptr<MockQRDetector>     qrDetector_;
#endif

    // Sartname §6.2: hangi gorev aktif. Default KAMIKAZE — kullanici
    // "Yarisma Baslat" -> "Kamikaze BASLAT" akisi ile direkt test eder.
    // Hava-hava istegi olursa "Mod: Hava-Hava" butonuyla acilir.
    MissionMode mission_mode_ = MissionMode::KAMIKAZE;

    std::mutex mtx_;

    // Uçuş verisi
    double my_lat_=0, my_lon_=0, my_alt_=0;
    double my_heading_=0, my_pitch_=0, my_roll_=0;
    double my_speed_=0, my_battery_=0;

    // Mod takibi
    std::string current_flight_mode_ = "UNKNOWN";
    bool        was_autonomous_      = false;
    int         manual_mode_count_   = 0;
    double      autonomous_elapsed_s_= 0.0;

    // H — Otonomi uyarı durumları (eşik geçişinde tek seferlik uyarı için).
    // Şartname 7.2.2: müsabaka süresinin %75'inden azı otonom ise alan işgal
    // cezası uygulanır + görev puanları geçersiz sayılır. %80'in altına düşünce
    // uyar (5% buffer), %75'in altına düşünce kritik uyar.
    bool autonomy_warned_low_      = false; // <80%
    bool autonomy_warned_critical_ = false; // <75%

    // Müsabaka sayacı
    std::chrono::steady_clock::time_point match_start_time_;

    // Sunucu saati ofseti
    int64_t clock_offset_ms_ = 0;

    // Takip durumu
    int    current_target_        = 0;
    double current_track_elapsed_ = 0;
    std::set<int>  tracked_teams_;
    std::thread    tele_thread_, sel_thread_;

    // GoTo filtre
    uint64_t last_goto_cache_version_ = 0;
    double   last_goto_bearing_       = -1.0;
    std::chrono::steady_clock::time_point last_goto_time_{};

    // Vision / lock
    bool vision_locked_     = false;
    int  last_lock_team_id_ = 0;
    int  last_lock_cx_=0, last_lock_cy_=0;
    int  last_lock_w_=0,  last_lock_h_=0;

    // Şartnameye uygun kilitlenme — takip sırasında sürekli 1
    int current_kilitlenme_ = 0;   // ← EKLENDI
    int current_bbox_cx_=0, current_bbox_cy_=0;
    int current_bbox_w_=0,  current_bbox_h_=0;

    // Lock tamamlanınca bir kez gönderilecek
    int pending_kilitlenme_ = 0;
    int pending_lock_cx_=0, pending_lock_cy_=0;
    int pending_lock_w_=0,  pending_lock_h_=0;

    // HSS kaçınma
    std::vector<HSSZone> cached_hss_zones_;
    bool    hss_evading_             = false;
    int64_t hss_in_zone_ms_          = 0;  // bu girişte geçen süre
    int64_t hss_total_ms_            = 0;  // ← EKLENDI: müsabaka boyunca toplam
    int64_t hss_total_before_enter_  = 0;  // ← EKLENDI: bu girişten önceki toplam
    std::chrono::steady_clock::time_point hss_enter_time_;

    // Evade GoTo spam'ını engelle: aynı zone'dayken tekrar tekrar
    // yeni waypoint gönderirsek PX4 L1 navigator'ı sürekli sıfırlanır
    // ve uçak zone içinde spiral çizer (zigzag pursuit bug'ının aynısı).
    double  last_evade_lat_          = 0.0;
    double  last_evade_lon_          = 0.0;
    bool    evade_goto_sent_         = false;
    std::chrono::steady_clock::time_point last_evade_goto_time_;

    // ----------------------------------------------------------------
    // HSS kaçış mantığı:
    //  - Zone'a ilk girdiğinde tek bir kaçış noktası hesaplanır ve gönderilir.
    //  - Bu noktaya ulaşana (veya zone'dan çıkana) kadar YENİ GoTo gönderilmez.
    //    Böylece PX4 L1 navigator sürekli sıfırlanmıyor, uçak zone içinde
    //    spiral çizmek yerine hesaplanan noktaya düz gidiyor.
    //  - Eğer 4 saniye geçmesine rağmen hâlâ zone içindeysek, o zaman taze
    //    konumla yeniden bir evade noktası hesaplanır (kurtarma).
    void checkHSSEvade(double lat, double lon, double alt) {
        if (cached_hss_zones_.empty()) return;

        bool in_any_zone = false;
        for (auto& z : cached_hss_zones_) {
            double safe_radius = z.yaricap_m * 1.2;
            if (GeoUtils::haversine(lat, lon, z.enlem, z.boylam) <= safe_radius) {
                in_any_zone = true;

                if (!hss_evading_) {
                    hss_evading_            = true;
                    hss_enter_time_         = std::chrono::steady_clock::now();
                    hss_in_zone_ms_         = 0;
                    hss_total_before_enter_ = hss_total_ms_;
                    evade_goto_sent_        = false;   // yeni giriş → yeni evade gönderilecek
                    std::cout << "[HSS] BOLGEYE GIRILDI! Toplam su ana kadar: "
                              << hss_total_ms_ / 1000.0 << "sn\n";
                }

                // Bu girişte geçen süre
                hss_in_zone_ms_ = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - hss_enter_time_).count();

                // Toplam = önceki toplam + bu girişte geçen süre (sıfırlanmaz)
                hss_total_ms_ = hss_total_before_enter_ + hss_in_zone_ms_;

                if (hss_in_zone_ms_ > 30000) {
                    std::cout << "[HSS] 30 SN ASILDI! Acil inis...\n";
                    bus_.publish(LandRequestEvent{});
                    return;
                }

                // Kaçış noktasını SADECE aşağıdaki koşullarda yeniden hesapla & gönder:
                //   a) Henüz hiç göndermedik (ilk giriş), VEYA
                //   b) 4 saniye geçti ve hâlâ zone içindeyiz (hedef nokta işe yaramıyor
                //      olabilir, rüzgar/hata → taze konumla tekrar hesapla).
                bool need_send = false;
                if (!evade_goto_sent_) {
                    need_send = true;
                } else {
                    auto since_last = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - last_evade_goto_time_).count();
                    if (since_last > 4000) {
                        need_send = true;
                        std::cout << "[HSS] Kacis 4sn'dir calismiyor, yeniden hesaplaniyor.\n";
                    }
                }

                if (need_send) {
                    double evade_lat, evade_lon;
                    // Tanjant kaçışı için uçağın mevcut yönelimi gerekli.
                    // Mutex altında oku — heading attitudeEvent thread'inde yazılıyor.
                    double my_hdg;
                    {
                        std::lock_guard<std::mutex> lk(mtx_);
                        my_hdg = my_heading_;
                    }
                    if (GeoUtils::calcEvadePoint(lat, lon, my_hdg, z, cfg_.hss_safe_margin_m,
                                                evade_lat, evade_lon)) {
                        bus_.publish(GoToRequestEvent{evade_lat, evade_lon, alt});
                        last_evade_lat_       = evade_lat;
                        last_evade_lon_       = evade_lon;
                        last_evade_goto_time_ = std::chrono::steady_clock::now();
                        evade_goto_sent_      = true;
                        std::cout << "[HSS] Tanjant kacis -> " << evade_lat << ", " << evade_lon
                                  << " (uçak hdg=" << (int)my_hdg << "°)"
                                  << " | Bu giris: " << hss_in_zone_ms_ / 1000.0
                                  << "sn | Toplam: " << hss_total_ms_ / 1000.0 << "sn\n";
                    }
                }
                break;
            }
        }

        if (!in_any_zone && hss_evading_) {
            auto out_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - hss_enter_time_).count();
            if (out_ms > hss_in_zone_ms_ + 3000) {
                std::cout << "[HSS] Bolge temizlendi. Toplam: "
                          << hss_total_ms_ / 1000.0 << "sn\n";
                hss_evading_     = false;
                hss_in_zone_ms_  = 0;
                evade_goto_sent_ = false;   // bir sonraki girişte yeniden gönder
                // hss_total_ms_ SIFIRLANMIYOR — toplam birikmeye devam eder
            }
        }
    }

    // ----------------------------------------------------------------
    void predictPosition(const RivalUAV& r, double dt,
                         double& out_lat, double& out_lon, double& out_alt) {
        double hdg_rad = GeoUtils::degToRad(r.iha_yonelme);
        double d_north = r.iha_hiz * std::cos(hdg_rad) * dt;
        double d_east  = r.iha_hiz * std::sin(hdg_rad) * dt;
        out_lat = r.iha_enlem  + d_north / 111320.0;
        out_lon = r.iha_boylam + d_east  /
                  (111320.0 * std::cos(GeoUtils::degToRad(r.iha_enlem)));
        out_alt = r.iha_irtifa;
    }

    bool shouldSendGoto(double new_bearing, uint64_t current_cache_ver) {
        if (current_cache_ver == last_goto_cache_version_) return false;
        auto now = std::chrono::steady_clock::now();
        double since_last = std::chrono::duration<double>(now - last_goto_time_).count();
        if (since_last < cfg_.goto_interval_sec) return false;
        if (last_goto_bearing_ >= 0) {
            double diff = GeoUtils::headingDiff(last_goto_bearing_, new_bearing);
            if (diff < cfg_.min_angle_change) return false;
        }
        return true;
    }

    void sendGoto(double lat, double lon, double alt,
                  double bearing, uint64_t cache_ver) {
        bus_.publish(GoToRequestEvent{lat, lon, alt});
        last_goto_cache_version_ = cache_ver;
        last_goto_bearing_       = bearing;
        last_goto_time_          = std::chrono::steady_clock::now();
    }

    // ----------------------------------------------------------------
    void telemetryLoop() {
        int interval_ms = (int)(1000.0 / cfg_.telemetry_hz);

        while (running_) {
            if (server_->login()) break;
            std::cerr << "[Competition] Sunucu girisi basarisiz, 2sn sonra...\n";
            for (int i = 0; i < 20 && running_; i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!running_) return;

        auto st        = server_->getServerTime();
        auto local_now = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        int64_t server_ms = ((int64_t)st.saat * 3600 +
                              st.dakika * 60 +
                              st.saniye) * 1000 + st.milisaniye;
        int64_t local_ms  = local_now % 86400000LL;
        clock_offset_ms_  = server_ms - local_ms;
        std::cout << "[Competition] Saat ofseti: " << clock_offset_ms_ << " ms\n";

        auto hss = server_->getHSSZones();
        selector_->setHSSZones(hss);
        cached_hss_zones_ = hss;
        // Sartname §6.2: yer hedefi (QR) konumunu al ve kamikaze
        // bilesenlerine ilet. Her musabaka turunda sunucu QR yi yeniler
        // (sartname §6.2 son paragraf: "Her müsabaka turunda QR kod
        // yenilenmektedir") — bu yuzden start()'ta bir kez almak yeterli.
        QRKoordinat qr = server_->getQRKoordinat();
        if (qr.enlem != 0.0 || qr.boylam != 0.0) {
            if (kamikaze_)   kamikaze_->setQRTarget(qr.enlem, qr.boylam);
#ifndef USE_REAL_CAMERA
            if (qrDetector_) qrDetector_->setQRTarget(qr.enlem, qr.boylam); // ← EKLENDI: mock geometri icin
#endif
            std::cout << "[Competition] QR cache: " << qr.enlem
                      << ", " << qr.boylam << "\n";
        } else {
            std::cerr << "[Competition] QR koordinati alinamadi! Kamikaze "
                         "kullanilamaz.\n";
        }

        mockDetector_->start();
        if (qrDetector_) qrDetector_->start();   // ← EKLENDI
        if (kamikaze_) kamikaze_->start();

        while (running_) {
            CompetitionTelemetryPacket p;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                p.takim_numarasi  = cfg_.team_number;
                p.iha_enlem       = my_lat_;
                p.iha_boylam      = my_lon_;
                p.iha_irtifa      = my_alt_;
                p.iha_dikilme     = my_pitch_;
                p.iha_yonelme     = my_heading_;
                p.iha_yatis       = my_roll_;
                p.iha_hiz         = my_speed_;
                p.iha_batarya     = my_battery_;
                p.gps_saati       = makeGpsSaati();

                p.iha_otonom = (current_flight_mode_ == "Mission" ||
                                current_flight_mode_ == "Offboard") ? 1 : 0;
                if (p.iha_otonom) autonomous_elapsed_s_ += interval_ms / 1000.0;

                // Şartnameye uygun: takip sırasında sürekli 1, bitince 0
                // current_kilitlenme_ selectorLoop tarafından set ediliyor
                p.iha_kilitlenme  = current_kilitlenme_;
                p.hedef_merkez_X  = current_bbox_cx_;
                p.hedef_merkez_Y  = current_bbox_cy_;
                p.hedef_genislik  = current_bbox_w_;
                p.hedef_yukseklik = current_bbox_h_;
            }

            server_->sendTelemetry(p);

            // Her 5 saniyede bir HSS güncelle
            static int hss_tick = 0;
            if (++hss_tick >= 10) {
                hss_tick = 0;
                auto new_hss = server_->getHSSZones();
                if (!new_hss.empty()) {
                    cached_hss_zones_ = new_hss;
                    selector_->setHSSZones(new_hss);
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
        }
    }

    // ----------------------------------------------------------------
    void selectorLoop() {
        for (int i = 0; i < 30 && running_; i++)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));

        while (running_) {

            double match_elapsed = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - match_start_time_).count();
            if (match_elapsed >= cfg_.match_duration_s) {
                std::cout << "[Competition] Musabaka suresi doldu! Otonom inis...\n";
                bus_.publish(LandRequestEvent{});
                stop();
                return;
            }

            double lat, lon, alt, hdg, spd;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                lat=my_lat_; lon=my_lon_; alt=my_alt_;
                hdg=my_heading_; spd=my_speed_;
            }

            checkHSSEvade(lat, lon, alt);

            if (hss_evading_) {
                // HSS'deyken kilitlenme=0, bbox=0, hedef seçme yapma
                // ANCAK rakipleri haritada göstermeye devam et — UI'da kaybolmasınlar.
                // Sadece "selected" ve "current_target_" sıfırlanır.
                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    current_kilitlenme_ = 0;
                    current_bbox_cx_ = current_bbox_cy_ = 0;
                    current_bbox_w_  = current_bbox_h_  = 0;
                }
                current_target_ = 0;  // takip yok, ama rakipler listede kalsın
                auto fresh_rivals = server_->getCachedRivals();
                sendGcsUpdate(fresh_rivals, lat, lon, TargetResult{});
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }

            // ─── MOD KONTROLU (sartname §6.2) ────────────────────────
            // KAMIKAZE modunda hava-hava hedef secimi YOK — KamikazeMission
            // kendi thread'inde ucagi yer hedefine yonlendiriyor. Biz sadece:
            //  (a) telemetry loop'un iha_kilitlenme=0 gondermesini surdururuz
            //      (rakip uçagi takip etmiyoruz),
            //  (b) GCS HUD'a kamikaze fazini eklemek icin sendGcsUpdate
            //      cagirmaya devam ederiz.
            // Hava-hava lock paketleri de bu modda gonderilmemeli — yoksa
            // hatali kilitlenme cezasi alabiliriz (sartname §6.1.1: hatali
            // tespit -30 puan).
            if (mission_mode_ == MissionMode::KAMIKAZE) {
                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    current_kilitlenme_ = 0;
                    current_bbox_cx_ = current_bbox_cy_ = 0;
                    current_bbox_w_  = current_bbox_h_  = 0;
                }
                current_target_ = 0;
                // GCS HUD icin standart paketi gonder + kamikaze ekle
                auto fresh_rivals = server_->getCachedRivals();
                sendGcsUpdate(fresh_rivals, lat, lon, TargetResult{});
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                continue;
            }
            // AIR_COMBAT modu (default) — asagidaki kod aynen devam eder.

            auto rivals = server_->getCachedRivals();
            if (rivals.empty()) {
                sendGcsUpdate(rivals, lat, lon, TargetResult{});
                std::this_thread::sleep_for(std::chrono::milliseconds(1000));
                continue;
            }

            auto result = selector_->select(lat, lon, alt, hdg, spd, rivals);
            sendGcsUpdate(rivals, lat, lon, result);

            if (!result.found) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }

            current_target_        = result.best.rival.takim_numarasi;
            current_track_elapsed_ = 0;

            std::cout << "[Hedef] Secildi: T" << current_target_
                      << " | " << (int)result.best.distance_m << "m"
                      << " | Puan: " << result.best.score << "\n";

            last_goto_cache_version_ = 0;
            last_goto_bearing_       = -1.0;

            lockTracker_->setExpectedTarget(current_target_);
            mockDetector_->setTarget(current_target_);
            {
                std::lock_guard<std::mutex> lk(mtx_);
                vision_locked_ = false;
                // Şartname: takip başlayınca iha_kilitlenme=1
                current_kilitlenme_ = 1;
            }

            double pred_lat, pred_lon, pred_alt;
            predictPosition(result.best.rival, cfg_.prediction_sec,
                            pred_lat, pred_lon, pred_alt);
            double brng = GeoUtils::bearing(lat, lon, pred_lat, pred_lon);
            sendGoto(pred_lat, pred_lon, pred_alt, brng, server_->getCacheVersion());

            auto t0             = std::chrono::steady_clock::now();
            bool lock_completed = false;

            while (running_) {
                double elapsed = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - t0).count();
                current_track_elapsed_ = elapsed;

                double me = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - match_start_time_).count();
                if (me >= cfg_.match_duration_s) {
                    std::cout << "[Competition] Takip sirasinda sure doldu!\n";
                    bus_.publish(LandRequestEvent{});
                    stop();
                    return;
                }

                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    lat=my_lat_; lon=my_lon_; alt=my_alt_;
                    hdg=my_heading_; spd=my_speed_;
                }

                checkHSSEvade(lat, lon, alt);
                if (hss_evading_) {
                    std::cout << "[Hedef] T" << current_target_
                              << " takip askiya alindi (HSS)\n";
                    lockTracker_->reset();
                    mockDetector_->setTarget(0);
                    // Takip bitti: kilitlenme=0
                    {
                        std::lock_guard<std::mutex> lk(mtx_);
                        current_kilitlenme_ = 0;
                        current_bbox_cx_ = current_bbox_cy_ = 0;
                        current_bbox_w_  = current_bbox_h_  = 0;
                    }
                    break;
                }

                // Takip sırasında LockTracker'dan gelen anlık bbox'ı yaz
                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    current_kilitlenme_ = 1;
                    current_bbox_cx_    = last_lock_cx_;
                    current_bbox_cy_    = last_lock_cy_;
                    current_bbox_w_     = last_lock_w_;
                    current_bbox_h_     = last_lock_h_;
                }

                bool vis_ok;
                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    vis_ok = vision_locked_;
                }
                if (elapsed >= cfg_.lock_time_s && vis_ok) {
                    lock_completed = true;
                    std::cout << "[KILIT] T" << current_target_
                              << " TAMAMLANDI (" << elapsed << "sn)\n";
                    break;
                }

                if (elapsed > cfg_.lock_time_s + 1.0 && !vis_ok) {
                    std::cout << "[Hedef] T" << current_target_
                              << " vision timeout, yeni hedef\n";
                    lockTracker_->reset();
                    mockDetector_->setTarget(0);
                    break;
                }

                auto fresh         = server_->getCachedRivals();
                uint64_t cache_ver = server_->getCacheVersion();
                bool found_target  = false;

                for (auto& r : fresh) {
                    if (r.takim_numarasi != current_target_) continue;
                    found_target = true;
                    predictPosition(r, cfg_.prediction_sec, pred_lat, pred_lon, pred_alt);
                    double new_brng = GeoUtils::bearing(lat, lon, pred_lat, pred_lon);
                    if (shouldSendGoto(new_brng, cache_ver))
                        sendGoto(pred_lat, pred_lon, pred_alt, new_brng, cache_ver);
                    break;
                }

                if (!found_target) {
                    std::cout << "[Hedef] T" << current_target_ << " kayboldu\n";
                    lockTracker_->reset();
                    mockDetector_->setTarget(0);
                    break;
                }

                sendGcsUpdate(fresh, lat, lon, result);
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }

            if (lock_completed) {
                tracked_teams_.insert(current_target_);
                selector_->markTracked(current_target_);

                // Lock bitti: kilitlenme=0
                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    current_kilitlenme_ = 0;
                    current_bbox_cx_ = current_bbox_cy_ = 0;
                    current_bbox_w_  = current_bbox_h_  = 0;
                }

                auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                now_ms += clock_offset_ms_;
                now_ms  = ((now_ms % 86400000LL) + 86400000LL) % 86400000LL;

                int rh  = (now_ms / 3600000) % 24;
                int rm  = (now_ms % 3600000)  / 60000;
                int rs  = (now_ms % 60000)     / 1000;
                int rms = (now_ms % 1000);

                server_->reportLock(rh, rm, rs, rms, 1);

                std::cout << "[Tracked] T" << current_target_
                          << " tamamlandi. Toplam: " << tracked_teams_.size()
                          << " | reportLock gonderildi\n";

                mockDetector_->setTarget(0);
            }

            current_track_elapsed_ = 0;
            current_target_        = 0;
        }
    }

    // ----------------------------------------------------------------
    void sendGcsUpdate(const std::vector<RivalUAV>& rivals,
                       double lat, double lon,
                       const TargetResult& result)
    {
        if (!gcsMessageHandler) return;

        double match_elapsed = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - match_start_time_).count();
        double autonomy_pct = match_elapsed > 0.1
            ? (autonomous_elapsed_s_ / match_elapsed * 100.0) : 0.0;

        // H — Otonomi eşik takibi. Şartname 7.2.2: %75 altı = alan işgal +
        // görev puanları geçersiz. Pilotun bunu anlık görmesi kritik. İlk 30
        // saniye içinde (otonomi henüz oturmamışken) yanlış alarm vermeyelim.
        // GCS'e iki ayrı bayrak gönderiyoruz (sarı/kırmızı uyarı için).
        bool autonomy_warning  = false;
        bool autonomy_critical = false;
        if (match_elapsed > 30.0) { // grace period
            if (autonomy_pct < 75.0) {
                autonomy_critical = true;
                if (!autonomy_warned_critical_) {
                    autonomy_warned_critical_ = true;
                    std::cout << "[KRITIK] *** OTONOMI %75 ALTINDA! ("
                              << (int)autonomy_pct << "%) GOREV PUANLARI GECERSIZ OLABILIR! ***\n";
                }
            } else if (autonomy_pct < 80.0) {
                autonomy_warning = true;
                if (!autonomy_warned_low_) {
                    autonomy_warned_low_ = true;
                    std::cout << "[UYARI] Otonomi %80'in altina dustu ("
                              << (int)autonomy_pct << "%). %75 sinirina dikkat.\n";
                }
            } else {
                // %80 üstüne çıktıysa bayrakları sıfırla — tekrar düşerse yine uyarsın
                autonomy_warned_low_      = false;
                autonomy_warned_critical_ = false;
            }
        }

        nlohmann::json cj;
        cj["active"]              = true;
        cj["rival_count"]         = (int)rivals.size();
        cj["current_target"]      = current_target_;
        cj["track_elapsed"]       = current_track_elapsed_;
        cj["lock_time"]           = cfg_.lock_time_s;
        cj["match_elapsed"]       = match_elapsed;
        cj["match_duration"]      = cfg_.match_duration_s;
        cj["manual_count"]        = manual_mode_count_;
        cj["manual_warning"]      = (manual_mode_count_ >= 3); // G — HUD bayrağı
        cj["autonomy_pct"]        = autonomy_pct;
        cj["autonomy_warning"]    = autonomy_warning;          // H — sarı
        cj["autonomy_critical"]   = autonomy_critical;         // H — kırmızı
        cj["hss_evading"]         = hss_evading_;
        cj["hss_in_zone_s"]       = hss_in_zone_ms_ / 1000.0;
        cj["hss_total_s"]         = hss_total_ms_   / 1000.0;  // ← EKLENDI

        nlohmann::json tarr = nlohmann::json::array();
        for (int t : tracked_teams_) tarr.push_back(t);
        cj["tracked_teams"] = tarr;

        auto& scored = result.all_scored;
        nlohmann::json rarr = nlohmann::json::array();
        for (auto& r : rivals) {
            double d = GeoUtils::haversine(lat, lon, r.iha_enlem, r.iha_boylam);
            nlohmann::json rj;
            rj["team"]     = r.takim_numarasi;
            rj["isim"]     = r.isim;
            rj["lat"]      = r.iha_enlem;
            rj["lon"]      = r.iha_boylam;
            rj["alt"]      = r.iha_irtifa;
            rj["hdg"]      = r.iha_yonelme;
            rj["spd"]      = r.iha_hiz;
            rj["dist"]     = (int)d;
            rj["selected"] = (r.takim_numarasi == current_target_);
            rj["tracked"]  = (tracked_teams_.count(r.takim_numarasi) > 0);
            rj["score"]    = 0;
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

        // Sartname §6.2: GCS pilotu hangi modda olunduğunu ve kamikaze
        // fazını HUD'da görmeli. KamikazeMission dahili bir snapshotJson
        // veriyor; biz bütün competition mesajının içine gömüyoruz ki
        // GCS tek bir pakette her şeyi alsın.
        cj["mission_mode"] = (mission_mode_ == MissionMode::KAMIKAZE)
                             ? "KAMIKAZE" : "AIR_COMBAT";
        if (kamikaze_) {
            cj["kamikaze"] = kamikaze_->snapshotJson();
        }

        gcsMessageHandler->setCompetitionData(cj);
    }

    // ----------------------------------------------------------------
    nlohmann::json makeGpsSaati() {
        auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        now_ms += clock_offset_ms_;
        now_ms  = ((now_ms % 86400000LL) + 86400000LL) % 86400000LL;

        int h  = (now_ms / 3600000) % 24;
        int m  = (now_ms % 3600000)  / 60000;
        int s  = (now_ms % 60000)     / 1000;
        int ms = (now_ms % 1000);
        return {{"saat",h},{"dakika",m},{"saniye",s},{"milisaniye",ms}};
    }
};