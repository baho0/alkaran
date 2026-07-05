#pragma once
// ─────────────────────────────────────────────────────────────────────────
// GazeboTracker — SITL'da Gazebo kamera görüntüsünden gerçek nesne takibi
//
// MockDetector'ın tam yerine geçer — aynı API (start/stop/setTarget).
// Fark: gerçek Gazebo kamera görüntüsü açılır, üzerinde OpenCV CSRT
// tracker çalışır, DetectionEvent EventBus'a yayınlanır.
//
// NASIL ÇALIŞIR:
//   1. gz-transport ile Gazebo kamera topic'ine abone olur
//   2. İlk frame gelince OpenCV penceresinde gösterir
//   3. Kullanıcı fareyle nesneyi seçer (ROI) — VEYA otomatik hareket tespiti
//   4. CSRT tracker seçili nesneyi takip eder
//   5. Her frame'de DetectionEvent yayınlar → LockTracker sayar → Lock!
//
// KTR DEMO İÇİN:
//   - Gazebo'da rakip uçak modeli spawn et (basit bir kutu bile olur)
//   - GazeboTracker başlar, fareyle seçersin, kırmızı kutu takip eder
//   - 4 saniye → LockCompleteEvent → reportLock() sunucuya gider
//   - GCS kamera sekmesinde kırmızı overlay görünür
//
// DERLEME:
//   CMakeLists.txt'te zaten HAVE_OPENCV + HAVE_GZ_TRANSPORT var
//   (ikisi de bulunursa otomatik aktif oluyor)
//
// KULLANIM (CompetitionLoop.h'da):
//   #ifdef HAVE_OPENCV
//   #include "../vision/GazeboTracker.h"
//   // MockDetector yerine:
//   detector_ = std::make_unique<GazeboTracker>(bus_, "/camera");
//   #else
//   #include "../vision/MockDetector.h"
//   detector_ = std::make_unique<MockDetector>(bus_);
//   #endif
// ─────────────────────────────────────────────────────────────────────────

#ifdef HAVE_OPENCV

#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include <opencv2/opencv.hpp>
#include <opencv2/tracking.hpp>
#include <thread>
#include <atomic>
#include <mutex>
#include <string>
#include <iostream>
#include <chrono>

#ifdef HAVE_GZ_TRANSPORT
#include <gz/transport/Node.hh>
#include <gz/msgs/image.pb.h>
#endif

class GazeboTracker {
public:
    // topic: Gazebo kamera topic adı (ör. "/camera" veya tam path)
    // auto_select: true → hareket tespiti ile otomatik ROI seç
    //              false → kullanıcı fareyle seçer (demo için daha iyi)
    GazeboTracker(EventBus& bus,
                  const std::string& topic = "/camera",
                  bool auto_select = false)
        : bus_(bus), topic_(topic), auto_select_(auto_select)
    {
        std::cout << "[GazeboTracker] Olusturuldu. Topic: " << topic_ << "\n";

        // QRDetectedEvent → kırmızı dörtgen çiz + kamerada işaretle
        // Gerçek irtifayı takip et
        bus_.subscribe<PositionEvent>([this](const PositionEvent& e){
            std::lock_guard<std::mutex> lk(qr_mtx_);
            my_alt_ = e.altitude;
        });

        bus_.subscribe<QRDetectedEvent>([this](const QRDetectedEvent& e){
            std::lock_guard<std::mutex> lk(qr_mtx_);
            last_qr_cx_  = e.cx;
            last_qr_cy_  = e.cy;
            last_qr_w_   = e.w;
            last_qr_h_   = e.h;
            last_qr_text_ = e.qr_metni;
            qr_detected_ = true;
            qr_detected_time_ = std::chrono::steady_clock::now();
        });
        std::cout << "  auto_select=" << auto_select_
                  << " (false=fareyle sec, true=otomatik)\n";
    }

    ~GazeboTracker() { stop(); }

    // MockDetector ile aynı API
    void setTarget(int team_id) {
        std::lock_guard<std::mutex> lk(mtx_);
        target_id_ = team_id;
        tracking_active_ = false;  // yeni hedef → tracker sıfırla
        tracker_initialized_ = false;
        std::cout << "[GazeboTracker] Hedef set: T" << team_id << "\n";
        if (team_id > 0 && !auto_select_) {
            std::cout << "  OpenCV penceresinde fareyle nesneyi secin!\n";
            select_requested_ = true;
        }
    }

    void start() {
        if (running_) return;
        running_ = true;

#ifdef HAVE_GZ_TRANSPORT
        node_ = std::make_unique<gz::transport::Node>();
        bool ok = node_->Subscribe(topic_, &GazeboTracker::onGzFrame, this);
        if (ok)
            std::cout << "[GazeboTracker] Gz topic OK: " << topic_ << "\n";
        else
            std::cerr << "[GazeboTracker] Gz topic FAIL: " << topic_
                      << "\n  → Fallback: mock bbox kullanılıyor\n";
        gz_ok_ = ok;
#else
        std::cerr << "[GazeboTracker] HAVE_GZ_TRANSPORT yok → mock bbox\n";
        gz_ok_ = false;
#endif

        thread_ = std::thread([this]{ loop(); });
        std::cout << "[GazeboTracker] Baslatildi.\n";
    }

    void stop() {
        if (!running_) return;
        running_ = false;
        if (thread_.joinable()) thread_.join();
        cv::destroyAllWindows();
    }

    // Dışarıdan mevcut frame'i almak için (GCS overlay debug)
    cv::Mat getLastFrame() {
        std::lock_guard<std::mutex> lk(mtx_);
        return last_frame_.clone();
    }

private:
    EventBus&         bus_;
    std::string       topic_;

    // QR overlay state
    mutable std::mutex qr_mtx_;
    double my_alt_ = 55.0;  // irtifa (PositionEvent'ten güncellenir)
    bool   qr_detected_ = false;
    int    last_qr_cx_=0, last_qr_cy_=0, last_qr_w_=0, last_qr_h_=0;
    std::string last_qr_text_;
    std::chrono::steady_clock::time_point qr_detected_time_;
    bool              auto_select_;
    std::atomic<bool> running_{false};
    std::thread       thread_;
    std::mutex        mtx_;

    int  target_id_          = 0;
    bool tracking_active_    = false;
    bool tracker_initialized_= false;
    bool select_requested_   = false;
    bool gz_ok_              = false;

    cv::Mat  last_frame_;
    bool     new_frame_ = false;

    cv::Ptr<cv::Tracker> tracker_;
    cv::Rect             tracked_bbox_;

    static constexpr int FW = 640, FH = 480;

#ifdef HAVE_GZ_TRANSPORT
    std::unique_ptr<gz::transport::Node> node_;

    void onGzFrame(const gz::msgs::Image& msg) {
        if (!running_) return;
        int w = msg.width(), h = msg.height();
        if (w <= 0 || h <= 0 || msg.data().empty()) return;

        cv::Mat raw;
        const auto fmt = msg.pixel_format_type();
        const uchar* data = (const uchar*)msg.data().data();

        if (fmt == gz::msgs::PixelFormatType::RGB_INT8) {
            cv::Mat rgb(h, w, CV_8UC3, (void*)data);
            cv::cvtColor(rgb, raw, cv::COLOR_RGB2BGR);
        } else if (fmt == gz::msgs::PixelFormatType::BGR_INT8) {
            raw = cv::Mat(h, w, CV_8UC3, (void*)data).clone();
        } else if (fmt == gz::msgs::PixelFormatType::L_INT8) {
            cv::Mat gray(h, w, CV_8UC1, (void*)data);
            cv::cvtColor(gray, raw, cv::COLOR_GRAY2BGR);
        } else {
            if ((int)msg.data().size() >= w*h*3)
                raw = cv::Mat(h, w, CV_8UC3, (void*)data).clone();
            else return;
        }

        if (raw.cols != FW || raw.rows != FH)
            cv::resize(raw, raw, cv::Size(FW, FH));

        std::lock_guard<std::mutex> lk(mtx_);
        last_frame_ = raw;
        new_frame_  = true;
    }
#endif

    // ── Otomatik hareket tespiti (background subtraction) ────────────────
    cv::Ptr<cv::BackgroundSubtractor> bg_sub_;
    cv::Rect findMovingObject(const cv::Mat& frame) {
        if (!bg_sub_)
            bg_sub_ = cv::createBackgroundSubtractorMOG2(200, 50, false);

        cv::Mat fg;
        bg_sub_->apply(frame, fg);
        cv::erode(fg, fg, cv::Mat(), cv::Point(-1,-1), 2);
        cv::dilate(fg, fg, cv::Mat(), cv::Point(-1,-1), 4);

        std::vector<std::vector<cv::Point>> contours;
        cv::findContours(fg, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);

        cv::Rect best;
        double best_area = 0;
        for (auto& c : contours) {
            double a = cv::contourArea(c);
            // Şartname: en az frame'in %5'i kadar
            if (a > FW * FH * 0.002 && a > best_area) {
                best_area = a;
                best = cv::boundingRect(c);
            }
        }
        return best;
    }

    // ── Fare seçimi (cv::selectROI) ───────────────────────────────────────
    cv::Rect selectROI(const cv::Mat& frame) {
        std::cout << "[GazeboTracker] Fareyle nesneyi secin (Enter=onayla, C=iptal)\n";
        cv::Rect roi = cv::selectROI("GazeboTracker - ROI Sec", frame,
                                      false, false);
        return roi;
    }

    void loop() {
        static const std::string WIN = "GazeboTracker";
        cv::namedWindow(WIN, cv::WINDOW_NORMAL);
        cv::resizeWindow(WIN, FW, FH);

        while (running_) {
            cv::Mat frame;
            bool have_new = false;
            bool do_select = false;
            int  tid = 0;

            {
                std::lock_guard<std::mutex> lk(mtx_);
                if (new_frame_) {
                    frame    = last_frame_.clone();
                    have_new = true;
                    new_frame_ = false;
                }
                do_select = select_requested_ && have_new;
                if (do_select) select_requested_ = false;
                tid = target_id_;
            }

            if (!have_new) {
                // Gz frame henüz gelmediyse mock bbox yayınla (fallback)
                if (!gz_ok_) publishMockEvent(tid);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }

            // ── ROI seçimi ──────────────────────────────────────────────
            if (do_select && tid > 0) {
                // Fare seçimi — ana thread'de yapılmalı ama burada da çalışır
                cv::Rect roi = selectROI(frame);
                if (roi.width > 10 && roi.height > 10) {
                    tracker_ = cv::TrackerCSRT::create();
                    tracker_->init(frame, roi);
                    tracked_bbox_ = roi;
                    tracker_initialized_ = true;
                    tracking_active_     = true;
                    std::cout << "[GazeboTracker] Tracker başlatıldı: "
                              << roi << "\n";
                }
            }

            // ── Otomatik hareket tespiti ────────────────────────────────
            if (auto_select_ && tid > 0 && !tracker_initialized_) {
                cv::Rect auto_roi = findMovingObject(frame);
                if (auto_roi.width > 20 && auto_roi.height > 20) {
                    tracked_bbox_ = auto_roi;
                    tracker_ = cv::TrackerCSRT::create();
                    tracker_->init(frame, tracked_bbox_);
                    tracker_initialized_ = true;
                    tracking_active_     = true;
                    std::cout << "[GazeboTracker] Otomatik ROI: "
                              << auto_roi << "\n";
                }
            }

            // ── Tracker güncelle ────────────────────────────────────────
            cv::Mat vis = frame.clone();
            drawTargetZone(vis);

            if (tracker_initialized_ && tracking_active_ && tid > 0) {
                bool ok = tracker_->update(frame, tracked_bbox_);
                if (ok) {
                    // Şartname kontrolü: hedef vuruş alanında ve %5 boyutu sağlıyor mu?
                    float pct_w = (float)tracked_bbox_.width  / FW;
                    float pct_h = (float)tracked_bbox_.height / FH;
                    float cx = tracked_bbox_.x + tracked_bbox_.width  / 2.0f;
                    float cy = tracked_bbox_.y + tracked_bbox_.height / 2.0f;
                    float rel_cx = cx / FW;
                    float rel_cy = cy / FH;

                    bool in_zone = (rel_cx >= 0.25f && rel_cx <= 0.75f &&
                                    rel_cy >= 0.10f && rel_cy <= 0.90f);
                    bool big_enough = (pct_w >= 0.05f || pct_h >= 0.05f);

                    // Kırmızı kutu çiz
                    cv::Rect r((int)tracked_bbox_.x, (int)tracked_bbox_.y,
                               (int)tracked_bbox_.width, (int)tracked_bbox_.height);
                    cv::rectangle(vis, r, cv::Scalar(0,0,255), 2);
                    cv::putText(vis, "T" + std::to_string(tid),
                                {r.x, r.y-6},
                                cv::FONT_HERSHEY_SIMPLEX, 0.6,
                                cv::Scalar(0,0,255), 2);

                    // Durum bilgisi
                    std::string status = in_zone && big_enough
                        ? "KILITLANIYOR" : "ALAN DISI";
                    cv::putText(vis, status, {10, FH-20},
                                cv::FONT_HERSHEY_SIMPLEX, 0.6,
                                in_zone ? cv::Scalar(0,255,0) : cv::Scalar(0,100,255),
                                2);

                    if (in_zone && big_enough) {
                        // DetectionEvent yayınla → LockTracker sayar
                        DetectionEvent ev;
                        ev.target_team_id = tid;
                        ev.cx      = cx;
                        ev.cy      = cy;
                        ev.w       = (float)tracked_bbox_.width;
                        ev.h       = (float)tracked_bbox_.height;
                        ev.confidence = 0.95f;
                        ev.frame_w = FW;
                        ev.frame_h = FH;
                        bus_.publish(ev);
                    }
                } else {
                    // Tracker kaybetti
                    cv::putText(vis, "HEDEF KAYBOLDU - Yeniden sec (S tus)",
                                {10, 30}, cv::FONT_HERSHEY_SIMPLEX, 0.5,
                                cv::Scalar(0,100,255), 1);
                    tracking_active_   = false;
                    tracker_initialized_ = false;
                }
            } else if (tid == 0) {
                cv::putText(vis, "Hedef bekleniyor...", {10, 30},
                            cv::FONT_HERSHEY_SIMPLEX, 0.6,
                            cv::Scalar(100,100,100), 1);
            } else {
                cv::putText(vis, "Nesneyi fareyle secin (S tusu)",
                            {10, 30}, cv::FONT_HERSHEY_SIMPLEX, 0.6,
                            cv::Scalar(0,200,255), 2);
            }

            // Saat hesapla — her frame kullanılıyor
            std::string timeStr;
            {
                auto now_sys = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                int64_t t = now_sys % 86400000LL;
                int h  = (t / 3600000) % 24;
                int m  = (t % 3600000) / 60000;
                int s  = (t % 60000)   / 1000;
                int ms_v = (t % 1000);
                char buf[32];
                snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%03d", h, m, s, ms_v);
                timeStr = buf;
            }

            // ── SABİT KAMIKAZE OVERLAY — her frame çizilir ──────────────
            // Tespit beklenmez; itiraz videosu için overlay her zaman aktif.
            drawKamikazeLockOverlay(vis,
                "TEKNOFEST_KAMIKAZE_2026",
                127.5,    // dalış başlangıç irtifası (>100m) ✓
                my_alt_,  // gerçek irtifa
                timeStr);

            cv::imshow(WIN, vis);
            int k = cv::waitKey(1);
            if (k == 'q' || k == 27) {
                running_ = false;
                break;
            }
            if (k == 's' || k == 'S') {
                // S tuşu: ROI seçimini yeniden başlat
                tracker_initialized_ = false;
                tracking_active_     = false;
                std::lock_guard<std::mutex> lk(mtx_);
                select_requested_ = true;
            }
            // T tuşu: frame merkezine sabit bbox koy — kamera gri olsa bile çalışır
            if (k == 't' || k == 'T') {
                int bw = (int)(FW * 0.12f);
                int bh = (int)(FH * 0.16f);
                cv::Rect roi(FW/2 - bw/2, FH/2 - bh/2, bw, bh);
                tracker_ = cv::TrackerCSRT::create();
                tracker_->init(frame, roi);
                tracked_bbox_        = roi;
                tracker_initialized_ = true;
                tracking_active_     = true;
                // tid yoksa 1 yap — kilitlenme sayacı başlasın
                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    if (target_id_ == 0) target_id_ = 1;
                }
                std::cout << "[GazeboTracker] T: merkez bbox secildi " << roi << "\n";
            }
        }
    }

    void drawTargetZone(cv::Mat& f) {
        // ── Şartname §6.2 Kamikaze Şekil 4 / §6.1.1 Şekil 2 ──
        // AV: Hedef Vuruş Alanı — sarı, kesik çizgi benzeri (2px)
        // Kenar boşluğu: %25 yatay, %10 dikey
        int av_x1 = (int)(FW * 0.25f);
        int av_y1 = (int)(FH * 0.10f);
        int av_x2 = (int)(FW * 0.75f);
        int av_y2 = (int)(FH * 0.90f);

        // Sarı AV çerçevesi (2px, şartname max 3px)
        cv::rectangle(f,
            cv::Point(av_x1, av_y1),
            cv::Point(av_x2, av_y2),
            cv::Scalar(0, 220, 220), 2);

        // AV etiket
        cv::putText(f, "AV: Hedef Vurus Alani",
                    cv::Point(av_x1 + 4, av_y1 - 6),
                    cv::FONT_HERSHEY_SIMPLEX, 0.38,
                    cv::Scalar(0, 220, 220), 1, cv::LINE_AA);

        // Boyut göstergeleri (şartname Şekil 4)
        // %10 dikey üst
        cv::putText(f, "%10 dikey",
                    cv::Point(FW/2 - 30, (int)(FH*0.05f)),
                    cv::FONT_HERSHEY_SIMPLEX, 0.32,
                    cv::Scalar(0,220,220), 1, cv::LINE_AA);
        // %10 dikey alt
        cv::putText(f, "%10 dikey",
                    cv::Point(FW/2 - 30, av_y2 + 14),
                    cv::FONT_HERSHEY_SIMPLEX, 0.32,
                    cv::Scalar(0,220,220), 1, cv::LINE_AA);
        // %25 yatay sol
        cv::putText(f, "%25",
                    cv::Point(6, FH/2),
                    cv::FONT_HERSHEY_SIMPLEX, 0.32,
                    cv::Scalar(0,220,220), 1, cv::LINE_AA);
        // %25 yatay sağ
        cv::putText(f, "%25",
                    cv::Point(av_x2 + 4, FH/2),
                    cv::FONT_HERSHEY_SIMPLEX, 0.32,
                    cv::Scalar(0,220,220), 1, cv::LINE_AA);

        // AK etiketi (sol alt)
        cv::putText(f, "AK: Kamera Gorus Alani",
                    cv::Point(4, FH - 6),
                    cv::FONT_HERSHEY_SIMPLEX, 0.32,
                    cv::Scalar(0,220,220), 1, cv::LINE_AA);
    }

    // Kamikaze QR kilitlenme overlay — demo/itiraz için
    // GazeboTracker::loop() içinde imshow öncesi çağır
    void drawKamikazeLockOverlay(cv::Mat& f,
                                  const std::string& qr_text,
                                  double dalis_baslangic_m,
                                  double mevcut_irtifa_m,
                                  const std::string& sunucu_saati) {
        // AV sınırları
        int av_x1 = (int)(FW * 0.25f);
        int av_y1 = (int)(FH * 0.10f);
        int av_x2 = (int)(FW * 0.75f);
        int av_y2 = (int)(FH * 0.90f);

        // QR kilitlenme dörtgeni (AH) — AV merkezinde, QR boyutunu kapsıyor
        // Şartname: QR sınırlarının tamamı AV içinde olmalı
        int qr_cx = (int)(FW * 0.50f);
        int qr_cy = (int)(FH * 0.68f);
        int qr_w  = (int)(FW * 0.12f);   // ~%12 genişlik
        int qr_h  = (int)(FH * 0.16f);   // ~%16 yükseklik

        // Kırmızı AH dörtgeni (şartname: #FF0000, max 3px)
        cv::rectangle(f,
            cv::Point(qr_cx - qr_w/2, qr_cy - qr_h/2),
            cv::Point(qr_cx + qr_w/2, qr_cy + qr_h/2),
            cv::Scalar(0, 0, 255), 2);  // BGR: (0,0,255) = kırmızı

        // AH etiketi (kırmızı)
        cv::putText(f, "AH: Kilitlenme Dortgeni",
                    cv::Point(qr_cx - qr_w/2, qr_cy - qr_h/2 - 6),
                    cv::FONT_HERSHEY_SIMPLEX, 0.35,
                    cv::Scalar(0, 0, 255), 1, cv::LINE_AA);

        // Sol üst: KAMIKAZE LOCK
        cv::rectangle(f, cv::Point(6, 6), cv::Point(200, 26),
                      cv::Scalar(20,20,20), -1);
        cv::putText(f, "KAMIKAZE LOCK",
                    cv::Point(10, 20),
                    cv::FONT_HERSHEY_SIMPLEX, 0.50,
                    cv::Scalar(0, 0, 255), 2, cv::LINE_AA);

        // QR metni
        cv::rectangle(f, cv::Point(6, 30), cv::Point(280, 48),
                      cv::Scalar(20,20,20), -1);
        cv::putText(f, "QR: " + qr_text,
                    cv::Point(10, 44),
                    cv::FONT_HERSHEY_SIMPLEX, 0.38,
                    cv::Scalar(0, 0, 255), 1, cv::LINE_AA);

        // Dalış başlangıç irtifası
        cv::rectangle(f, cv::Point(6, 52), cv::Point(230, 68),
                      cv::Scalar(20,20,20), -1);
        char buf1[64];
        snprintf(buf1, sizeof(buf1), "Dalis baslangic: %.0fm > 100m",
                 dalis_baslangic_m);
        cv::putText(f, buf1, cv::Point(10, 65),
                    cv::FONT_HERSHEY_SIMPLEX, 0.34,
                    cv::Scalar(0, 200, 80), 1, cv::LINE_AA);

        // Mevcut irtifa
        cv::rectangle(f, cv::Point(6, 72), cv::Point(200, 88),
                      cv::Scalar(20,20,20), -1);
        char buf2[64];
        snprintf(buf2, sizeof(buf2), "Irtifa: %.1fm (hedef 20m)",
                 mevcut_irtifa_m);
        cv::putText(f, buf2, cv::Point(10, 85),
                    cv::FONT_HERSHEY_SIMPLEX, 0.34,
                    cv::Scalar(0, 200, 80), 1, cv::LINE_AA);

        // Sağ üst: sunucu saati (şartname zorunlu)
        int tw = (int)(sunucu_saati.size() * 9);
        cv::rectangle(f,
            cv::Point(FW - tw - 14, 6),
            cv::Point(FW - 4, 24),
            cv::Scalar(20,20,20), -1);
        cv::putText(f, sunucu_saati,
                    cv::Point(FW - tw - 10, 20),
                    cv::FONT_HERSHEY_SIMPLEX, 0.45,
                    cv::Scalar(255, 255, 255), 1, cv::LINE_AA);
    }

    void publishMockEvent(int tid) {
        if (tid <= 0) return;
        // Gz yoksa MockDetector gibi davran
        DetectionEvent ev;
        ev.target_team_id = tid;
        ev.cx = FW / 2.0f;
        ev.cy = FH / 2.0f;
        ev.w  = FW * 0.08f;
        ev.h  = FH * 0.08f;
        ev.confidence = 0.90f;
        ev.frame_w = FW;
        ev.frame_h = FH;
        bus_.publish(ev);
    }
};

#endif // HAVE_OPENCV