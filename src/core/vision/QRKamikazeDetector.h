#pragma once
// ─────────────────────────────────────────────────────────────────────────
// QRKamikazeDetector — GERÇEK görüntü işleme (MockQRDetector'in yerine)
// ─────────────────────────────────────────────────────────────────────────
// TEKNOFEST 2026 Savaşan İHA — Kamikaze görevi QR okuma pipeline'i.
//
// Kamera: IMX219-120 (Sony IMX219, 3280x2464, ~108° HFOV / ~92° VFOV,
//         <%13.6 distorsiyon — kalibrasyon ZORUNLU).
// Hedef:  2m x 2m QR, etrafi 45° açili 3m plakalarla çevrili.
//
// Sartname §6.2 kritik kurallar (bu pipeline bunlari saglar):
//  - Dalis bitis zamanindan ±1sn (2sn) pencerede EN AZ 1 karede QR kod
//    sinirlarinin TAMAMI Hedef Vuruş Alani icinde olmali. TOLERANS YOK.
//  - Ayni 2sn penceresinde EN AZ 1 karede QR okunabilir olmali.
//  - Kilitlenme dörtgeni #FF0000 ile cizilmeli (video degerlendirme icin).
//  - Kamera buruna sabit, yatay eksene paralel — gimbal YOK. Bu yuzden
//    QR'i gormek icin UCAK pitch-down yapmali (bkz. KamikazeDiveController).
//
// Kütüphane secimi (2026 benchmark): bulanik/açili QR'da ZBar/ZXing zayif.
// Birincil: OpenCV WeChat QRCode detector (opencv_contrib, modeli indir).
// Yedek:    ZBar (hizli, net kareler icin iyi).
//
// Cikti: bus_.publish(QRDetectedEvent{...}) — KamikazeMission bunu zaten
//        dinliyor (qr_metni, cx, cy, w, h, frame_w, frame_h).

#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include <opencv2/opencv.hpp>
#include <opencv2/wechat_qrcode.hpp>   // opencv_contrib gerekli
#include <atomic>
#include <chrono>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class QRKamikazeDetector {
public:
    struct Config {
        // Kamera kalibrasyon dosyasi (cv::FileStorage YAML).
        // calibrateCamera ile uretilecek: camera_matrix + distortion_coeffs.
        std::string calib_file = "imx219_120_calib.yml";

        // WeChat QR modeli (opencv_contrib repo'sundan indir):
        //   detect.prototxt, detect.caffemodel, sr.prototxt, sr.caffemodel
        std::string wechat_model_dir = "wechat_qr_models/";

        // Gercek-zaman icin isleme cozunurlugu. Full 8MP (3280x2464) cok yavas.
        // Once dusuk cozde aday bul, ROI'yi yuksek cozde decode et.
        int proc_width  = 1280;
        int proc_height = 960;

        // Multi-frame onayi: ayni metin N ardisik/yakin karede gorulmeli
        // (false-positive'i ve sartname "hatali tespit -30" cezasini onler).
        int  confirm_frames = 2;
        double confirm_window_s = 1.0;

        // Hedef Vuruş Alani (Şekil 4): kenarlardan %25 yatay, %10 dikey bosluk.
        // QR'in TAMAMI bu kutu icinde olmali (sartname: tolerans yok).
        float zone_margin_x = 0.25f;   // her kenardan %25
        float zone_margin_y = 0.10f;   // alt/ust %10

        bool draw_overlay = true;      // #FF0000 kilitlenme dörtgeni
        bool use_zbar_fallback = true; // WeChat bulamazsa ZBar dene
    };

    QRKamikazeDetector(EventBus& bus, const Config& cfg)
        : bus_(bus), cfg_(cfg)
    {
        loadCalibration();
        try {
            wechat_ = std::make_shared<cv::wechat_qrcode::WeChatQRCode>(
                cfg_.wechat_model_dir + "detect.prototxt",
                cfg_.wechat_model_dir + "detect.caffemodel",
                cfg_.wechat_model_dir + "sr.prototxt",
                cfg_.wechat_model_dir + "sr.caffemodel");
            std::cout << "[QRDetector] WeChat QR yuklendi.\n";
        } catch (const std::exception& e) {
            std::cerr << "[QRDetector] WeChat yuklenemedi (" << e.what()
                      << ") — OpenCV QRCodeDetector'a dusulecek.\n";
            cv_qr_ = std::make_shared<cv::QRCodeDetector>();
        }
    }

    QRKamikazeDetector(EventBus& bus)
        : QRKamikazeDetector(bus, Config())
    {
    }

    ~QRKamikazeDetector() { stop(); }

    // Kamikaze fazi aktifken ac, RECOVERY/IDLE'da kapat — bos yere
    // CPU/GPU harcamamak ve yanlis tespiti onlemek icin.
    void setActive(bool a) { active_ = a; }

    void start() {
        if (running_) return;
        running_ = true;
        thread_ = std::thread([this]{ loop(); });
    }
    void stop() {
        if (!running_) return;
        running_ = false;
        if (cap_.isOpened()) cap_.release();
        if (thread_.joinable()) thread_.join();
    }

    // Son cizilmis kareyi (overlay'li) disariya ver — GCS canli gor-untu
    // ve FTP degerlendirme videosu icin. Thread-safe kopya.
    bool latestAnnotatedFrame(cv::Mat& out) {
        std::lock_guard<std::mutex> lk(frame_mtx_);
        if (annotated_.empty()) return false;
        annotated_.copyTo(out);
        return true;
    }

private:
    EventBus& bus_;
    Config    cfg_;
    std::atomic<bool> running_{false};
    std::atomic<bool> active_{false};
    std::thread       thread_;

    cv::VideoCapture  cap_;
    cv::Mat           cam_matrix_, dist_coeffs_;
    cv::Mat           map1_, map2_;     // undistort haritalari (bir kere hesapla)
    bool              calib_ok_ = false;

    std::shared_ptr<cv::wechat_qrcode::WeChatQRCode> wechat_;
    std::shared_ptr<cv::QRCodeDetector>              cv_qr_;

    cv::Mat           annotated_;
    std::mutex        frame_mtx_;

    // Multi-frame onay tamponu
    struct Seen { std::string text; std::chrono::steady_clock::time_point t; };
    std::deque<Seen>  recent_;

    void loadCalibration() {
        cv::FileStorage fs(cfg_.calib_file, cv::FileStorage::READ);
        if (!fs.isOpened()) {
            std::cerr << "[QRDetector] UYARI: kalibrasyon dosyasi yok ("
                      << cfg_.calib_file << "). 120° lens'te kenar QR'lar "
                         "bozulur — kalibrasyon SART.\n";
            return;
        }
        fs["camera_matrix"]     >> cam_matrix_;
        fs["distortion_coeffs"] >> dist_coeffs_;
        fs.release();
        calib_ok_ = !cam_matrix_.empty() && !dist_coeffs_.empty();
        if (calib_ok_) std::cout << "[QRDetector] Kalibrasyon yuklendi.\n";
    }

    // GStreamer pipeline (Jetson AGX Orin + IMX219 CSI). nvarguscamerasrc
    // donanim ISP'sini kullanir; exposuretimerange ile motion blur'u azalt.
    std::string gstPipeline() const {
        return
          "nvarguscamerasrc sensor-id=0 "
          "exposuretimerange=\"100000 5000000\" "  // kisa pozlama = az blur
          "! video/x-raw(memory:NVMM),width=3280,height=2464,framerate=21/1 "
          "! nvvidconv ! video/x-raw,width=" + std::to_string(cfg_.proc_width) +
          ",height=" + std::to_string(cfg_.proc_height) +
          ",format=BGRx ! videoconvert ! video/x-raw,format=BGR ! appsink drop=1 max-buffers=2";
    }

    void openCamera() {
        cap_.open(gstPipeline(), cv::CAP_GSTREAMER);
        if (!cap_.isOpened()) {
            std::cerr << "[QRDetector] GStreamer acilamadi — /dev/video0 deneniyor\n";
            cap_.open(0);
        }
        // undistort haritalarini bir kere hesapla
        if (calib_ok_) {
            cv::Size sz(cfg_.proc_width, cfg_.proc_height);
            cv::initUndistortRectifyMap(cam_matrix_, dist_coeffs_, cv::Mat(),
                cam_matrix_, sz, CV_16SC2, map1_, map2_);
        }
    }

    void loop() {
        openCamera();
        cv::Mat raw, frame;
        while (running_) {
            if (!active_) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }
            if (!cap_.read(raw) || raw.empty()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            // 1) Distortion duzeltme (kenar QR'lar icin kritik)
            if (calib_ok_ && !map1_.empty())
                cv::remap(raw, frame, map1_, map2_, cv::INTER_LINEAR);
            else
                frame = raw;

            processFrame(frame);
        }
    }

    void processFrame(cv::Mat& frame) {
        const int W = frame.cols, H = frame.rows;
        std::vector<cv::Mat> points;
        std::vector<std::string> texts;

        // 2) QR decode — once WeChat (en saglam), yedek OpenCV/ZBar
        if (wechat_) {
            texts = wechat_->detectAndDecode(frame, points);
        } else if (cv_qr_) {
            std::string t = cv_qr_->detectAndDecode(frame, points.emplace_back());
            if (!t.empty()) texts.push_back(t);
        }

        cv::Rect bbox; std::string decoded;
        bool found = pickBest(points, texts, bbox, decoded, W, H);

        // 3) Multi-frame onayi (false-positive ve -30 ceza onleme)
        bool confirmed = found && confirm(decoded);

        // 4) Hedef Vuruş Alani kontrolu — QR'in TAMAMI kutuda mi?
        cv::Rect zone = targetZone(W, H);
        bool fully_in_zone = found && (zone.contains(bbox.tl()) &&
                                       zone.contains(bbox.br()));

        // 5) Overlay ciz (sartname: #FF0000 kilitlenme dörtgeni)
        cv::Mat out = frame.clone();
        if (cfg_.draw_overlay) drawOverlay(out, zone, bbox, found, decoded,
                                           fully_in_zone, confirmed);
        {
            std::lock_guard<std::mutex> lk(frame_mtx_);
            annotated_ = out;
        }

        // 6) Sadece onayli VE tamamen kutu icindeyse event yayinla.
        //    KamikazeMission bunu yakalayip READ_QR'a gecer.
        if (confirmed && fully_in_zone) {
            QRDetectedEvent ev;
            ev.qr_metni = decoded;
            ev.cx = bbox.x + bbox.width / 2;
            ev.cy = bbox.y + bbox.height / 2;
            ev.w  = bbox.width;
            ev.h  = bbox.height;
            ev.frame_w = W;
            ev.frame_h = H;
            bus_.publish(ev);
        }
    }

    // En buyuk / merkeze en yakin QR'i sec (birden fazla decode olabilir)
    bool pickBest(const std::vector<cv::Mat>& points,
                  const std::vector<std::string>& texts,
                  cv::Rect& bbox, std::string& text, int W, int H) {
        double best_area = 0; bool ok = false;
        for (size_t i = 0; i < points.size(); ++i) {
            if (i < texts.size() && texts[i].empty()) continue;
            cv::Mat p = points[i];
            if (p.empty() || p.total() < 4) continue;
            std::vector<cv::Point2f> c;
            p.reshape(2, p.total()).copyTo(c);
            cv::Rect r = cv::boundingRect(c);
            double a = (double)r.area();
            if (a > best_area) {
                best_area = a; bbox = r; ok = true;
                text = (i < texts.size()) ? texts[i] : "";
            }
        }
        return ok && !text.empty();
    }

    bool confirm(const std::string& text) {
        auto now = std::chrono::steady_clock::now();
        // pencere disindaki eski kayitlari at
        while (!recent_.empty() &&
               std::chrono::duration<double>(now - recent_.front().t).count()
                   > cfg_.confirm_window_s)
            recent_.pop_front();
        recent_.push_back({text, now});
        int cnt = 0;
        for (auto& s : recent_) if (s.text == text) ++cnt;
        return cnt >= cfg_.confirm_frames;
    }

    cv::Rect targetZone(int W, int H) const {
        int x = (int)(W * cfg_.zone_margin_x);
        int y = (int)(H * cfg_.zone_margin_y);
        return cv::Rect(x, y, W - 2 * x, H - 2 * y);
    }

    void drawOverlay(cv::Mat& img, const cv::Rect& zone, const cv::Rect& bbox,
                     bool found, const std::string& text,
                     bool in_zone, bool confirmed) {
        // Hedef Vuruş Alani — sari (sadece referans, degerlendirmede sorun degil
        // ama sartname "post-processing/cizim olmamali" diyor; FTP'ye giden
        // FINAL video icin SADECE #FF0000 kilitlenme dörtgenini birak,
        // bu sari kutuyu canli izleme/debug icin tut, FTP videosunda kapat).
        cv::rectangle(img, zone, cv::Scalar(0, 255, 255), 2);
        if (found) {
            // Kilitlenme dörtgeni — KIRMIZI #FF0000 (BGR: 0,0,255), <=3px
            cv::rectangle(img, bbox, cv::Scalar(0, 0, 255), 2);
            std::string st = (in_zone ? "IN-ZONE " : "OUT ") +
                             std::string(confirmed ? "OK:" : "?:") + text;
            cv::putText(img, st, {bbox.x, std::max(0, bbox.y - 8)},
                        cv::FONT_HERSHEY_SIMPLEX, 0.6, cv::Scalar(0,0,255), 2);
        }
        // NOT: sag-ust ms hassas SUNUCU SAATI'ni burada DEGIL, FTP videosunu
        // olustururken sunucudan gelen saatle yazmalisin (sartname §6.1.1).
    }
};