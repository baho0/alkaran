#pragma once
// ─────────────────────────────────────────────────────────────────────────
// KamikazeMission v2 — BASITLESTIRILMIS AKIS
// ─────────────────────────────────────────────────────────────────────────
// Kullanici akisi (senin istedigin):
//   1. "Yarisma Baslat" basilir → CompetitionLoop ayagа kalkar, QR koordinati
//      sunucudan alinir, KamikazeMission HAZIR olur. Hicbir takip baslamaz.
//   2. "Kamikaze BASLAT" basilir → uçagin SU ANKI irtifasi kaydedilir,
//      QR ustune git + 30 m irtifaya in (DIVE).
//   3. QR kameradan okunur → reportKamikaze() HTTP POST.
//   4. Sonra eski irtifaya geri don (RECOVERY).
//   5. DONE — bu musabakada bir daha tetiklenmez (sartname §6.2: 1 puan).
//
// Faz makinesi:
//   IDLE      → bekliyor
//   DIVE      → QR'a yatayda yonlen + 30 m irtifaya in
//   READ_QR   → kamerada QR'i ara, okununca paketi gonder
//   RECOVERY  → kayitli baslangic irtifasina geri don
//   DONE      → tekrar tetiklenmez

#include "CompetitionServer.h"
#include "CompetitionTypes.h"
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include "../communication/gcs/GCSMessageHandler.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

enum class KamikazePhase {
    IDLE = 0,
    DIVE,
    READ_QR,
    RECOVERY,
    DONE,
    FAILED
};

struct KamikazeConfig {
    // Sartname §6.2: dalis bitisinde minimum guvenli irtifa.
    // QR plakalari 3 m yukseklikte, sabit kanat dönüş yarıçapı + emniyet
    // payı. 30 m, senin istediğin değer.
    double dive_target_alt_m = 30.0;
    // QR ustunde sayilmak icin yatay mesafe esigi (kamera FOV ~60°,
    // 30m irtifada 30m yarıçap şartname §6.2 vurus alani gevsek tutmak).
    double qr_overhead_dist_m = 25.0;
    // QR okuma timeout — DIVE'da QR yakalayamadiysak ABORT.
    // 148m'den 30m'ye inip QR uzerinde gecmek 30sn'den uzun surebilir,
    // sabit kanat ucak hizla iniste donus ve seyir gerektirir.
    double dive_timeout_s = 60.0;
    // Recovery — eski irtifaya donus icin tampon
    double recovery_alt_buffer_m = 5.0;
};

class KamikazeMission {
public:
    KamikazeMission(EventBus& bus,
                    CompetitionServer* server,
                    const KamikazeConfig& cfg = {})
        : bus_(bus), server_(server), cfg_(cfg)
    {
        bus_.subscribe<PositionEvent>([this](const PositionEvent& e) {
            std::lock_guard<std::mutex> lk(mtx_);
            my_lat_ = e.latitude; my_lon_ = e.longitude; my_alt_ = e.altitude;
        });

        bus_.subscribe<QRDetectedEvent>([this](const QRDetectedEvent& e) {
            std::lock_guard<std::mutex> lk(mtx_);
            last_qr_metni_   = e.qr_metni;
            last_qr_cx_      = e.cx;
            last_qr_cy_      = e.cy;
            last_qr_w_       = e.w;
            last_qr_h_       = e.h;
            last_qr_frame_w_ = e.frame_w;
            last_qr_frame_h_ = e.frame_h;
            last_qr_time_    = std::chrono::steady_clock::now();
            qr_seen_ = true;
        });

        bus_.subscribe<KamikazeStartEvent>([this](const KamikazeStartEvent&){
            requestStart();
        });
        bus_.subscribe<KamikazeAbortEvent>([this](const KamikazeAbortEvent&){
            requestAbort();
        });

        std::cout << "[Kamikaze] Hazir (v4 — throttle aktif). Dalis hedef irtifa: "
                  << cfg_.dive_target_alt_m << "m\n";
    }

    ~KamikazeMission() { stop(); }

    void setQRTarget(double lat, double lon) {
        std::lock_guard<std::mutex> lk(mtx_);
        qr_lat_ = lat; qr_lon_ = lon;
        qr_known_ = (lat != 0.0 || lon != 0.0);
        std::cout << "[Kamikaze] QR hedefi: " << lat << ", " << lon
                  << (qr_known_ ? "" : " (gecersiz)") << "\n";
    }

    void start() {
        if (running_) return;
        running_ = true;
        thread_ = std::thread([this]{ loop(); });
        std::cout << "[Kamikaze] Thread baslatildi (IDLE — buton bekleniyor)\n";
    }

    void stop() {
        if (!running_) return;
        running_ = false;
        if (thread_.joinable()) thread_.join();
        std::cout << "[Kamikaze] Durduruldu.\n";
    }

    void resetForNewMatch() {
        std::lock_guard<std::mutex> lk(mtx_);
        phase_ = KamikazePhase::IDLE;
        score_claimed_in_match_ = false;
        qr_seen_ = false;
        last_qr_metni_.clear();
        std::cout << "[Kamikaze] Yeni musabaka — durum sifirlandi.\n";
    }

    KamikazePhase getPhase() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return phase_;
    }

    nlohmann::json snapshotJson() const {
        std::lock_guard<std::mutex> lk(mtx_);
        nlohmann::json j;
        j["phase"]        = phaseName(phase_);
        j["qr_known"]     = qr_known_;
        j["qr_lat"]       = qr_lat_;
        j["qr_lon"]       = qr_lon_;
        j["dist_to_qr_m"] = (qr_known_ ?
            GeoUtils::haversine(my_lat_, my_lon_, qr_lat_, qr_lon_) : 0.0);
        j["qr_metni"]         = last_qr_metni_;
        j["score_claimed"]    = score_claimed_in_match_;
        j["start_alt_m"]      = start_alt_;
        j["target_alt_m"]     = cfg_.dive_target_alt_m;
        return j;
    }

    GCSMessageHandler* gcsMessageHandler = nullptr;

private:
    EventBus&                      bus_;
    CompetitionServer*             server_ = nullptr;
    KamikazeConfig                 cfg_;
    std::atomic<bool>              running_{false};
    std::thread                    thread_;
    mutable std::mutex             mtx_;

    double my_lat_ = 0.0, my_lon_ = 0.0, my_alt_ = 0.0;

    bool   qr_known_ = false;
    double qr_lat_ = 0.0, qr_lon_ = 0.0;

    bool   qr_seen_ = false;
    std::string last_qr_metni_;
    int    last_qr_cx_ = 0, last_qr_cy_ = 0;
    int    last_qr_w_  = 0, last_qr_h_  = 0;
    int    last_qr_frame_w_ = 640, last_qr_frame_h_ = 480;
    std::chrono::steady_clock::time_point last_qr_time_;

    KamikazePhase phase_ = KamikazePhase::IDLE;
    bool          start_requested_ = false;
    bool          abort_requested_ = false;
    bool          score_claimed_in_match_ = false;

    // Buton basildigindaki irtifa — RECOVERY'de buraya geri donulur
    double start_alt_ = 0.0;
    std::chrono::steady_clock::time_point dive_start_time_;
    std::chrono::steady_clock::time_point dive_end_time_;
    nlohmann::json dive_start_server_time_;

    // GoTo throttle — PX4 L1 navigator'i her komutta sifirlaniyor.
    // Spam yaparsak ucak hicbir hedefe ulasamaz. Sadece hedef DEGISTIGINDE
    // veya 5sn refresh icin gonderiyoruz. Hava-hava pursuit'te ayni mantik
    // CompetitionLoop'ta zaten var.
    double last_goto_lat_ = 999.0;
    double last_goto_lon_ = 999.0;
    double last_goto_alt_ = -999.0;
    std::chrono::steady_clock::time_point last_goto_time_;
    static constexpr double kGotoRefreshSec = 5.0;
    static constexpr double kGotoEpsM       = 5.0;

    static const char* phaseName(KamikazePhase p) {
        switch (p) {
            case KamikazePhase::IDLE:     return "IDLE";
            case KamikazePhase::DIVE:     return "DIVE";
            case KamikazePhase::READ_QR:  return "READ_QR";
            case KamikazePhase::RECOVERY: return "RECOVERY";
            case KamikazePhase::DONE:     return "DONE";
            case KamikazePhase::FAILED:   return "FAILED";
        }
        return "?";
    }

    void requestStart() {
        std::lock_guard<std::mutex> lk(mtx_);
        if (score_claimed_in_match_) {
            std::cout << "[Kamikaze] Bu musabakada zaten puan alindi (sartname "
                         "§6.2: musabaka basina 1).\n";
            return;
        }
        if (!qr_known_) {
            std::cout << "[Kamikaze] QR koordinati YOK — once 'Yarisma Baslat' "
                         "basilmali (sunucudan QR cekiliyor).\n";
            return;
        }
        if (phase_ != KamikazePhase::IDLE && phase_ != KamikazePhase::DONE
            && phase_ != KamikazePhase::FAILED) {
            std::cout << "[Kamikaze] Zaten aktif (faz=" << phaseName(phase_)
                      << "), istek yok sayildi.\n";
            return;
        }
        start_requested_ = true;
        std::cout << "[Kamikaze] *** START istendi — DIVE'a gecilecek ***\n";
    }

    void requestAbort() {
        std::lock_guard<std::mutex> lk(mtx_);
        abort_requested_ = true;
        std::cout << "[Kamikaze] *** ABORT istendi ***\n";
    }

    bool isQRInLockBox() const {
        if (last_qr_frame_w_ <= 0 || last_qr_frame_h_ <= 0) return false;
        float cx = (float)last_qr_cx_ / (float)last_qr_frame_w_;
        float cy = (float)last_qr_cy_ / (float)last_qr_frame_h_;
        float w  = (float)last_qr_w_  / (float)last_qr_frame_w_;
        float h  = (float)last_qr_h_  / (float)last_qr_frame_h_;
        if (cx < 0.25f || cx > 0.75f) return false;
        if (cy < 0.10f || cy > 0.90f) return false;
        if (w < 0.06f && h < 0.06f) return false;
        return true;
    }

    nlohmann::json makeServerTime() const {
        auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        now_ms = ((now_ms % 86400000LL) + 86400000LL) % 86400000LL;
        int h  = (now_ms / 3600000) % 24;
        int m  = (now_ms % 3600000)  / 60000;
        int s  = (now_ms % 60000)     / 1000;
        int ms = (now_ms % 1000);
        return {{"saat",h},{"dakika",m},{"saniye",s},{"milisaniye",ms}};
    }

    // Throttled GoTo — ayni hedefi tekrar tekrar gondermez. PX4 L1
    // navigator'i her GoTo'da sifirlandigi icin spam zigzag pursuit
    // bug'ina yol acar (CompetitionLoop pursuit'te ayni cozum var).
    void sendGotoThrottled(double lat, double lon, double alt) {
        double dlat = std::abs(lat - last_goto_lat_) * 111320.0;
        double dlon = std::abs(lon - last_goto_lon_) * 111320.0
                      * std::cos(lat * M_PI / 180.0);
        double dalt = std::abs(alt - last_goto_alt_);
        double diff_m = std::sqrt(dlat*dlat + dlon*dlon);

        auto now = std::chrono::steady_clock::now();
        double since = std::chrono::duration<double>(
            now - last_goto_time_).count();

        bool first   = (last_goto_lat_ > 180.0);
        bool changed = (diff_m > kGotoEpsM) || (dalt > kGotoEpsM);
        bool refresh = (since > kGotoRefreshSec);

        if (first || changed || refresh) {
            bus_.publish(GoToRequestEvent{lat, lon, alt});
            last_goto_lat_  = lat;
            last_goto_lon_  = lon;
            last_goto_alt_  = alt;
            last_goto_time_ = now;
            std::cout << "[Kamikaze] GoTo: " << lat << "," << lon
                      << " alt=" << alt
                      << (first ? " (ilk)"
                          : changed ? " (yeni hedef)"
                          : " (refresh 5sn)") << "\n";
        }
        // else: sessizce atla — log spam yok
    }

    // Throttle state'ini sifirla — yeni faz baslarken cagrilir.
    void resetGotoThrottle() {
        last_goto_lat_ = 999.0;
        last_goto_lon_ = 999.0;
        last_goto_alt_ = -999.0;
    }

    void loop() {
        while (running_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));

            KamikazePhase p;
            bool start_req, abort_req;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                p = phase_;
                start_req = start_requested_; start_requested_ = false;
                abort_req = abort_requested_; abort_requested_ = false;
            }

            if (abort_req && p != KamikazePhase::IDLE && p != KamikazePhase::DONE) {
                std::cout << "[Kamikaze] ABORT: RECOVERY'ye geciliyor.\n";
                transition(KamikazePhase::RECOVERY);
                continue;
            }

            switch (p) {
                case KamikazePhase::IDLE:
                    if (start_req) initiateDive();
                    break;
                case KamikazePhase::DIVE:     runDive();      break;
                case KamikazePhase::READ_QR:  runReadQR();    break;
                case KamikazePhase::RECOVERY: runRecovery();  break;
                case KamikazePhase::DONE:
                case KamikazePhase::FAILED:
                    std::this_thread::sleep_for(std::chrono::milliseconds(300));
                    break;
            }
        }
    }

    void transition(KamikazePhase to) {
        std::lock_guard<std::mutex> lk(mtx_);
        std::cout << "[Kamikaze] " << phaseName(phase_) << " → "
                  << phaseName(to) << "\n";
        phase_ = to;
        // Yeni faza gecince throttle state'i sifirla — eski hedef
        // hatirlanmasin, yeni hedef ilk komutta hemen gitsin.
        last_goto_lat_ = 999.0;
        last_goto_lon_ = 999.0;
        last_goto_alt_ = -999.0;
    }

    // Buton basilinca: SU ANKI irtifayi kaydet, dalis baslat
    void initiateDive() {
        double alt_now;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            alt_now = my_alt_;
            start_alt_ = alt_now;  // RECOVERY'de buraya doneriz
            dive_start_time_ = std::chrono::steady_clock::now();
            dive_start_server_time_ = makeServerTime();
        }
        std::cout << "[Kamikaze] DIVE BASLIYOR — Baslangic irtifa: "
                  << alt_now << "m, Hedef: " << cfg_.dive_target_alt_m
                  << "m, QR'a in!\n";
        transition(KamikazePhase::DIVE);
    }

    void runDive() {
        // QR'a yatayda yonel + dive_target_alt_m irtifaya in
        double qlat, qlon, my_alt, my_lat, my_lon;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            qlat = qr_lat_; qlon = qr_lon_;
            my_alt = my_alt_; my_lat = my_lat_; my_lon = my_lon_;
        }
        sendGotoThrottled(qlat, qlon, cfg_.dive_target_alt_m);

        // Periyodik durum log'u — 2sn'de bir, ne durumda oldugumuzu görelim
        auto now = std::chrono::steady_clock::now();
        static auto last_log = std::chrono::steady_clock::time_point{};
        if (std::chrono::duration<double>(now - last_log).count() > 2.0) {
            double dist_h = GeoUtils::haversine(my_lat, my_lon, qlat, qlon);
            std::cout << "[Kamikaze] DIVE ilerliyor — irtifa: " << my_alt
                      << "m (hedef 30m), QR'a yatay: " << dist_h << "m\n";
            last_log = now;
        }

        // QR'i kamerada görüyor muyuz?
        bool qr_in_box = false;
        bool qr_recent = false;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            qr_in_box = qr_seen_ && isQRInLockBox() && !last_qr_metni_.empty();
            if (qr_seen_) {
                auto since = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - last_qr_time_).count();
                qr_recent = (since < 500);
            }
        }

        if (qr_in_box && qr_recent) {
            transition(KamikazePhase::READ_QR);
            return;
        }

        // Timeout kontrolu
        double elapsed;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            elapsed = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - dive_start_time_).count();
        }
        if (elapsed > cfg_.dive_timeout_s) {
            std::cout << "[Kamikaze] DIVE timeout (" << cfg_.dive_timeout_s
                      << "sn) — QR yakalanamadi, RECOVERY.\n";
            transition(KamikazePhase::RECOVERY);
        }
    }

    void runReadQR() {
        // QR okundu — paketi gonder + RECOVERY
        nlohmann::json st_basla, st_bitis;
        std::string qr_metni;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            st_basla = dive_start_server_time_;
            qr_metni = last_qr_metni_;
            dive_end_time_ = std::chrono::steady_clock::now();
        }
        st_bitis = makeServerTime();

        if (!server_) {
            std::cerr << "[Kamikaze] server_ NULL — paket gonderilemedi.\n";
            transition(KamikazePhase::FAILED);
            return;
        }

        bool ok = server_->reportKamikaze(
            st_basla["saat"],   st_basla["dakika"],
            st_basla["saniye"], st_basla["milisaniye"],
            st_bitis["saat"],   st_bitis["dakika"],
            st_bitis["saniye"], st_bitis["milisaniye"],
            qr_metni);

        if (ok) {
            {
                std::lock_guard<std::mutex> lk(mtx_);
                score_claimed_in_match_ = true;
            }
            std::cout << "[Kamikaze] *** PUAN ALINDI: '" << qr_metni << "' ***\n";
        } else {
            std::cerr << "[Kamikaze] reportKamikaze HATA — yine de RECOVERY\n";
        }
        transition(KamikazePhase::RECOVERY);
    }

    void runRecovery() {
        // Eski irtifaya geri don
        double qlat, qlon, target_alt;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            qlat = qr_lat_; qlon = qr_lon_;
            target_alt = start_alt_ + cfg_.recovery_alt_buffer_m;
        }

        // QR'in 100m otesine, baslangic irtifasinda yonlen
        sendGotoThrottled(qlat + 0.0009, qlon, target_alt);

        // Baslangic irtifasina yaklasinca DONE
        double alt_now;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            alt_now = my_alt_;
        }

        if (alt_now >= start_alt_ - 10.0) {
            std::cout << "[Kamikaze] RECOVERY tamamlandi — "
                      << alt_now << "m irtifaya geri donuldu.\n";
            bool claimed;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                claimed = score_claimed_in_match_;
            }
            transition(claimed ? KamikazePhase::DONE : KamikazePhase::FAILED);
        }
    }
};