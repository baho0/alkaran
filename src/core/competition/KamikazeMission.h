#pragma once
// ─────────────────────────────────────────────────────────────────────────
// KamikazeMission v5 — ALIGN + DIK DALIS (set_attitude) + GERCEK QR
// ─────────────────────────────────────────────────────────────────────────
// DEGISIKLIK (v4 -> v5):
//  * Yeni ALIGN fazi: dalistan ONCE QR'in yatay yakinina + 100m+ irtifaya
//    goto ile gel. Sartname §6.2: dalis baslangici >=100m olmali.
//  * DIVE artik goto_location DEGIL. PX4 v1.15 fixed-wing'de goto sig iner
//    ve hedefte daire atar (forum dogruladi). Onun yerine Offboard
//    set_attitude ile DIK dalis (~-50° pitch). QR'in etrafi 45° açili 3m
//    plakalarla cevrili — sig acida QR gorulemez, dik dalis ZORUNLU.
//  * QR okununca erken pullout (toparlanma), sonra RECOVERY.
//
// Faz makinesi:
//   IDLE   → bekliyor (buton)
//   ALIGN  → goto: QR yatay yakini + 100m+ irtifa
//   DIVE   → Offboard set_attitude, dik dalis, QR'a heading
//   READ_QR→ QR okundu, paket gonder, pullout tetikle
//   RECOVERY→ Offboard birak, baslangic irtifasina don
//   DONE   → tekrar tetiklenmez (sartname §6.2: musabaka basina 1 puan)
//
// NOT: Bu sinif MAVSDK'ya DOGRUDAN dokunmaz — event yayinlar
// (OffboardStartEvent, DiveAttitudeEvent, OffboardStopEvent, GoToRequestEvent)
// ve EventController bunlari MAVSDK'ya cevirir. Mevcut mimariye uyumlu.

#include "CompetitionServer.h"
#include "CompetitionTypes.h"
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include "../communication/gcs/GCSMessageHandler.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

enum class KamikazePhase {
    IDLE = 0,
    ALIGN,
    DIVE,
    READ_QR,
    RECOVERY,
    DONE,
    FAILED
};

struct KamikazeConfig {
    // ── ALIGN ──
    // Dalis baslangic irtifasi (kalkis pistine goreli). Sartname §6.2:
    // EN AZ 100m. Emniyet payi ile 120m. ALIGN bu irtifaya cikar/tutar.
    double align_alt_m = 120.0;
    // QR'a olan yatay mesafe bu degerin altina inince dalisa GECMEYE hazir.
    // Cok yakindan dalarsan dik aci tutamazsin; ~120-150m ideal yaklasma.
    double align_horizontal_m = 130.0;

    // ── DIVE (set_attitude) ──
    // Dik dalis pitch (negatif=burun asagi). 45° plakalari gecmek icin
    // teorik min -45°; emniyet+FOV payi ile -50°. SITL'de -45..-55 tara.
    float  dive_pitch_deg = -50.0f;
    float  dive_throttle  = 0.25f;   // dik dalista hiz cabuk artar, dusuk tut
    float  dive_roll_deg  = 0.0f;    // kanatlar duz = kararli QR goruntusu

    // ── PULLOUT (toparlanma) ──
    // Bu irtifaya inilince (QR okunmasa bile) toparlanmaya gec.
    // Sartname: uçus min irtifasinin altina inme = ALAN DISI (-200).
    // Bu degeri yarisma min irtifasinin USTUNDE tut.
    double pullout_alt_m     = 40.0;
    float  pullout_pitch_deg = 15.0f;
    float  pullout_throttle  = 0.85f;
    // Pullout'ta bu irtifa kazanilinca Offboard birak, RECOVERY'ye gec.
    double pullout_climb_m   = 30.0;

    // ── Timeout / Recovery ──
    double dive_timeout_s        = 25.0;  // dik dalis kisa surer
    double align_timeout_s       = 40.0;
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
            last_qr_cx_      = e.cx;     last_qr_cy_ = e.cy;
            last_qr_w_       = e.w;      last_qr_h_  = e.h;
            last_qr_frame_w_ = e.frame_w; last_qr_frame_h_ = e.frame_h;
            last_qr_time_    = std::chrono::steady_clock::now();
            qr_seen_ = true;
        });

        bus_.subscribe<KamikazeStartEvent>([this](const KamikazeStartEvent&){
            requestStart();
        });
        bus_.subscribe<KamikazeAbortEvent>([this](const KamikazeAbortEvent&){
            requestAbort();
        });

        std::cout << "[Kamikaze] Hazir (v5 — ALIGN+dik dalis). "
                     "Dive pitch: " << cfg_.dive_pitch_deg
                  << "°, align irtifa: " << cfg_.align_alt_m << "m\n";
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
        // Guvenlik: Offboard acik kaldiysa birak
        bus_.publish(OffboardStopEvent{});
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
        j["dive_pitch_deg"]   = cfg_.dive_pitch_deg;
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
    bool          offboard_active_ = false;

    double start_alt_ = 0.0;
    std::chrono::steady_clock::time_point align_start_time_;
    std::chrono::steady_clock::time_point dive_start_time_;
    std::chrono::steady_clock::time_point dive_end_time_;
    nlohmann::json dive_start_server_time_;

    // GoTo throttle (ALIGN/RECOVERY fazlarinda — DIVE goto kullanmaz)
    double last_goto_lat_ = 999.0, last_goto_lon_ = 999.0, last_goto_alt_ = -999.0;
    std::chrono::steady_clock::time_point last_goto_time_;
    static constexpr double kGotoRefreshSec = 5.0;
    static constexpr double kGotoEpsM       = 5.0;

    static const char* phaseName(KamikazePhase p) {
        switch (p) {
            case KamikazePhase::IDLE:     return "IDLE";
            case KamikazePhase::ALIGN:    return "ALIGN";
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
            std::cout << "[Kamikaze] Bu musabakada zaten puan alindi.\n";
            return;
        }
        if (!qr_known_) {
            std::cout << "[Kamikaze] QR koordinati YOK — once 'Yarisma Baslat'.\n";
            return;
        }
        if (phase_ != KamikazePhase::IDLE && phase_ != KamikazePhase::DONE
            && phase_ != KamikazePhase::FAILED) {
            std::cout << "[Kamikaze] Zaten aktif (faz=" << phaseName(phase_)
                      << ").\n";
            return;
        }
        start_requested_ = true;
        std::cout << "[Kamikaze] *** START — ALIGN'a gecilecek ***\n";
    }

    void requestAbort() {
        std::lock_guard<std::mutex> lk(mtx_);
        abort_requested_ = true;
        std::cout << "[Kamikaze] *** ABORT istendi ***\n";
    }

    // QR kameranin kilitlenme dortgeninde + yeterli boyutta mi?
    // Sartname §6.2 Hedef Vuruş Alani: kenarlardan %25 yatay, %10 dikey.
    // QR'in TAMAMI bu kutuda olmali. Asagidaki esikler bunu yaklasik kontrol
    // eder; gercek "tamami icinde" kontrolu QRKamikazeDetector'da yapilir.
    bool isQRInLockBox() const {
        if (last_qr_frame_w_ <= 0 || last_qr_frame_h_ <= 0) return false;
        float cx = (float)last_qr_cx_ / (float)last_qr_frame_w_;
        float cy = (float)last_qr_cy_ / (float)last_qr_frame_h_;
        float w  = (float)last_qr_w_  / (float)last_qr_frame_w_;
        float h  = (float)last_qr_h_  / (float)last_qr_frame_h_;
        if (cx < 0.25f || cx > 0.75f) return false;
        if (cy < 0.10f || cy > 0.90f) return false;
        if (w < 0.05f && h < 0.05f) return false;   // §6.2 min %5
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

    // QR'a olan pusula yonu (derece). Dik dalista burnu QR'a cevirmek icin.
    float bearingToQR(double mlat, double mlon, double qlat, double qlon) const {
        double dLon = (qlon - mlon) * M_PI / 180.0;
        double y = std::sin(dLon) * std::cos(qlat * M_PI / 180.0);
        double x = std::cos(mlat * M_PI / 180.0) * std::sin(qlat * M_PI / 180.0) -
                   std::sin(mlat * M_PI / 180.0) * std::cos(qlat * M_PI / 180.0) *
                   std::cos(dLon);
        double b = std::atan2(y, x) * 180.0 / M_PI;
        return (float)std::fmod(b + 360.0, 360.0);
    }

    void sendGotoThrottled(double lat, double lon, double alt) {
        double dlat = std::abs(lat - last_goto_lat_) * 111320.0;
        double dlon = std::abs(lon - last_goto_lon_) * 111320.0
                      * std::cos(lat * M_PI / 180.0);
        double dalt = std::abs(alt - last_goto_alt_);
        double diff_m = std::sqrt(dlat*dlat + dlon*dlon);
        auto now = std::chrono::steady_clock::now();
        double since = std::chrono::duration<double>(now - last_goto_time_).count();
        bool first   = (last_goto_lat_ > 180.0);
        bool changed = (diff_m > kGotoEpsM) || (dalt > kGotoEpsM);
        bool refresh = (since > kGotoRefreshSec);
        if (first || changed || refresh) {
            bus_.publish(GoToRequestEvent{lat, lon, alt});
            last_goto_lat_ = lat; last_goto_lon_ = lon; last_goto_alt_ = alt;
            last_goto_time_ = now;
        }
    }

    void loop() {
        while (running_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100)); // 10Hz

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
                if (offboard_active_) { bus_.publish(OffboardStopEvent{});
                                        offboard_active_ = false; }
                transition(KamikazePhase::RECOVERY);
                continue;
            }

            switch (p) {
                case KamikazePhase::IDLE:
                    if (start_req) initiateAlign();
                    break;
                case KamikazePhase::ALIGN:    runAlign();    break;
                case KamikazePhase::DIVE:     runDive();     break;
                case KamikazePhase::READ_QR:  runReadQR();   break;
                case KamikazePhase::RECOVERY: runRecovery(); break;
                case KamikazePhase::DONE:
                case KamikazePhase::FAILED:
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                    break;
            }
        }
    }

    void transition(KamikazePhase to) {
        std::lock_guard<std::mutex> lk(mtx_);
        std::cout << "[Kamikaze] " << phaseName(phase_) << " → "
                  << phaseName(to) << "\n";
        phase_ = to;
        last_goto_lat_ = 999.0; last_goto_lon_ = 999.0; last_goto_alt_ = -999.0;
    }

    // Buton basilinca: irtifayi kaydet, ALIGN'a gec
    void initiateAlign() {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            start_alt_ = my_alt_;
            align_start_time_ = std::chrono::steady_clock::now();
        }
        std::cout << "[Kamikaze] ALIGN — QR yatay yakini + "
                  << cfg_.align_alt_m << "m irtifaya yonleniliyor.\n";
        transition(KamikazePhase::ALIGN);
    }

    // ALIGN: goto ile QR'in yatay yakinina + align_alt_m irtifaya gel.
    // Yakin + yeterince yuksekteysek dalisa gec.
    void runAlign() {
        double qlat, qlon, mlat, mlon, malt;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            qlat = qr_lat_; qlon = qr_lon_;
            mlat = my_lat_; mlon = my_lon_; malt = my_alt_;
        }
        // QR'in tam ustune degil, yatay yaklasma noktasina git (irtifayi koru)
        sendGotoThrottled(qlat, qlon, cfg_.align_alt_m);

        double dist_h = GeoUtils::haversine(mlat, mlon, qlat, qlon);
        bool high_enough = (malt >= cfg_.align_alt_m - 10.0);
        bool close_enough = (dist_h <= cfg_.align_horizontal_m);

        static auto last_log = std::chrono::steady_clock::time_point{};
        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration<double>(now - last_log).count() > 2.0) {
            std::cout << "[Kamikaze] ALIGN — irtifa:" << malt << "/"
                      << cfg_.align_alt_m << "m, QR yatay:" << dist_h << "/"
                      << cfg_.align_horizontal_m << "m\n";
            last_log = now;
        }

        if (high_enough && close_enough) {
            beginDive();
            return;
        }

        double el;
        { std::lock_guard<std::mutex> lk(mtx_);
          el = std::chrono::duration<double>(now - align_start_time_).count(); }
        if (el > cfg_.align_timeout_s) {
            std::cout << "[Kamikaze] ALIGN timeout — yine de dalisa gecilecek.\n";
            beginDive();
        }
    }

    // DIVE'a giris: Offboard'i baslat, dive baslangic zamanini kaydet
    void beginDive() {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            dive_start_time_ = std::chrono::steady_clock::now();
            dive_start_server_time_ = makeServerTime();
        }
        bus_.publish(OffboardStartEvent{});
        bus_.publish(KamikazeDiveStartedEvent{});   // ← EKLE
        offboard_active_ = true;
        std::cout << "[Kamikaze] *** DIK DALIS — pitch=" << cfg_.dive_pitch_deg
                  << "° ***\n";
        transition(KamikazePhase::DIVE);
    }

    // DIVE: her tick set_attitude (dik), QR'a heading. QR okunursa READ_QR.
    void runDive() {
        double qlat, qlon, mlat, mlon, malt;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            qlat = qr_lat_; qlon = qr_lon_;
            mlat = my_lat_; mlon = my_lon_; malt = my_alt_;
        }

        // Min irtifaya inildiyse QR okunamadan da pullout
        if (malt <= cfg_.pullout_alt_m) {
            std::cout << "[Kamikaze] Min irtifa (" << cfg_.pullout_alt_m
                      << "m) — QR okunamadi, PULLOUT.\n";
            doPullout();
            transition(KamikazePhase::RECOVERY);
            return;
        }

        // Dik dalis attitude komutu (>=10Hz)
        float yaw = bearingToQR(mlat, mlon, qlat, qlon);
        bus_.publish(DiveAttitudeEvent{cfg_.dive_roll_deg, cfg_.dive_pitch_deg,
                                       yaw, cfg_.dive_throttle});

        static auto last_log = std::chrono::steady_clock::time_point{};
        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration<double>(now - last_log).count() > 1.0) {
            double dist_h = GeoUtils::haversine(mlat, mlon, qlat, qlon);
            std::cout << "[Kamikaze] DIVE — irtifa:" << malt << "m yaw:"
                      << yaw << "° QR yatay:" << dist_h << "m\n";
            last_log = now;
        }

        // QR okundu mu?
        bool qr_in_box = false, qr_recent = false;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            qr_in_box = qr_seen_ && isQRInLockBox() && !last_qr_metni_.empty();
            if (qr_seen_) {
                auto since = std::chrono::duration_cast<std::chrono::milliseconds>(
                    now - last_qr_time_).count();
                qr_recent = (since < 500);
            }
        }
        if (qr_in_box && qr_recent) {
            transition(KamikazePhase::READ_QR);
            return;
        }

        double el;
        { std::lock_guard<std::mutex> lk(mtx_);
          el = std::chrono::duration<double>(now - dive_start_time_).count(); }
        if (el > cfg_.dive_timeout_s) {
            std::cout << "[Kamikaze] DIVE timeout — PULLOUT, RECOVERY.\n";
            doPullout();
            transition(KamikazePhase::RECOVERY);
        }
    }

    // Toparlanma: burun yukari + gaz, hedef irtifaya cikinca Offboard birak.
    // Blocking degil — birkac saniye attitude basip Offboard'i birakir.
    void doPullout() {
        double mlat, mlon, qlat, qlon, malt, target;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            mlat = my_lat_; mlon = my_lon_; malt = my_alt_;
            qlat = qr_lat_; qlon = qr_lon_;
            target = malt + cfg_.pullout_climb_m;
        }
        float yaw = bearingToQR(mlat, mlon, qlat, qlon);
        auto t0 = std::chrono::steady_clock::now();
        // 4 saniye boyunca burun yukari at, sonra Offboard birak
        while (running_ &&
               std::chrono::duration<double>(
                   std::chrono::steady_clock::now() - t0).count() < 4.0) {
            bus_.publish(DiveAttitudeEvent{0.0f, cfg_.pullout_pitch_deg,
                                           yaw, cfg_.pullout_throttle});
            double cur;
            { std::lock_guard<std::mutex> lk(mtx_); cur = my_alt_; }
            if (cur >= target) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        bus_.publish(OffboardStopEvent{});   // PX4 Hold moduna gecer
        bus_.publish(KamikazeRecoveryEvent{});   // ← EKLE
        offboard_active_ = false;
        std::cout << "[Kamikaze] PULLOUT tamam — Offboard birakildi.\n";
    }

    void runReadQR() {
        nlohmann::json st_basla, st_bitis;
        std::string qr_metni;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            st_basla = dive_start_server_time_;
            qr_metni = last_qr_metni_;
            dive_end_time_ = std::chrono::steady_clock::now();
        }
        st_bitis = makeServerTime();

        // QR okundu — once paketi gonder (sartname: dalis bitisinden <=2sn),
        // sonra dik daliştan toparlan.
        if (!server_) {
            std::cerr << "[Kamikaze] server_ NULL.\n";
            doPullout();
            transition(KamikazePhase::FAILED);
            return;
        }

        bool ok = server_->reportKamikaze(
            st_basla["saat"], st_basla["dakika"], st_basla["saniye"],
            st_basla["milisaniye"],
            st_bitis["saat"], st_bitis["dakika"], st_bitis["saniye"],
            st_bitis["milisaniye"], qr_metni);

        if (ok) {
            { std::lock_guard<std::mutex> lk(mtx_); score_claimed_in_match_ = true; }
            std::cout << "[Kamikaze] *** PUAN ALINDI: '" << qr_metni << "' ***\n";
        } else {
            std::cerr << "[Kamikaze] reportKamikaze HATA.\n";
        }

        doPullout();
        transition(KamikazePhase::RECOVERY);
    }

    void runRecovery() {
        // Offboard birakilmis olmali (doPullout). Normal goto ile baslangic
        // irtifasina ve QR'in 100m otesine don.
        double qlat, qlon, target_alt, alt_now;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            qlat = qr_lat_; qlon = qr_lon_;
            target_alt = start_alt_ + cfg_.recovery_alt_buffer_m;
            alt_now = my_alt_;
        }
        sendGotoThrottled(qlat + 0.0009, qlon, target_alt);

        if (alt_now >= start_alt_ - 10.0) {
            std::cout << "[Kamikaze] RECOVERY tamamlandi — " << alt_now
                      << "m.\n";
            bool claimed;
            { std::lock_guard<std::mutex> lk(mtx_); claimed = score_claimed_in_match_; }
            transition(claimed ? KamikazePhase::DONE : KamikazePhase::FAILED);
        }
    }
};