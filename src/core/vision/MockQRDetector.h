#pragma once
// ─────────────────────────────────────────────────────────────────────────
// MockQRDetector — SITL test icin QR detector simulasyonu
// ─────────────────────────────────────────────────────────────────────────
// Sartname §6.2: kamikaze ve kilitlenme icin AYNI kamera kullanilir.
// Gercekte (yarisma alaninda) Jetson uzerinde D80 video stream'i
// uzerinde ZBar/ZXing/OpenCV ile QR okumasi yapilacak. SITL'da boyle
// bir kameramiz YOK — bu mock, ucagin QR koordinatina yatay yakin oldugu
// VE yeterince alcakta oldugu durumlarda QRDetectedEvent yayinlar.
//
// Vurus alani simulasyonu icin geometrik kosullar:
//   - Yatay mesafe < 30 m (uçak QR'in tam ustune iniyor)
//   - 30 m < irtifa < 80 m   (cok yuksekte QR cok kucuk gorunur,
//                              cok alcakta kamerada kalmaz)
//
// QR metni: fake_server.py /api/qr_koordinati endpoint'i bir QR metni
// dondurmuyor — sadece koordinat. Gercekte yarisma sunucusu QR yi
// fiziksel olarak yere yerlestiriyor; metin uçaktaki kameranin gordugu
// metindir. Test icin fake_server'a bir metin alani ekleyip oradan da
// alabiliriz, simdilik sabit "TEST_QR_2026" donduruyoruz.

#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include "../competition/CompetitionTypes.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <mutex>
#include <random>
#include <string>
#include <thread>

class MockQRDetector {
public:
    MockQRDetector(EventBus& bus, std::string mock_metni = "TEST_QR_2026")
        : bus_(bus), mock_metni_(std::move(mock_metni)) {
        bus_.subscribe<PositionEvent>([this](const PositionEvent& e) {
            std::lock_guard<std::mutex> lk(mtx_);
            my_lat_ = e.latitude; my_lon_ = e.longitude; my_alt_ = e.altitude;
        });
        std::cout << "[MockQRDetector] Hazir, QR metni: '"
                  << mock_metni_ << "'\n";
    }

    ~MockQRDetector() { stop(); }

    void setQRTarget(double lat, double lon) {
        std::lock_guard<std::mutex> lk(mtx_);
        qr_lat_ = lat; qr_lon_ = lon; qr_known_ = true;
        std::cout << "[MockQRDetector] QR koordinati alindi: "
                  << lat << ", " << lon << "\n";
    }

    void start() {
        if (running_) return;
        running_ = true;
        thread_ = std::thread([this]{ loop(); });
        std::cout << "[MockQRDetector] Baslatildi (10 Hz)\n";
    }

    void stop() {
        if (!running_) return;
        running_ = false;
        if (thread_.joinable()) thread_.join();
    }

private:
    EventBus&         bus_;
    std::string       mock_metni_;
    std::atomic<bool> running_{false};
    std::thread       thread_;
    std::mutex        mtx_;

    double my_lat_=0, my_lon_=0, my_alt_=0;
    bool   qr_known_ = false;
    double qr_lat_=0, qr_lon_=0;

    static constexpr int FW = 640, FH = 480;

    void loop() {
        std::mt19937 rng(123);
        std::uniform_real_distribution<float> jitter(-15.f, 15.f);

        while (running_) {
            double lat, lon, alt, qlat, qlon;
            bool   known;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                lat=my_lat_; lon=my_lon_; alt=my_alt_;
                qlat=qr_lat_; qlon=qr_lon_; known=qr_known_;
            }

            if (known) {
                double dist = GeoUtils::haversine(lat, lon, qlat, qlon);
                // QR'i "gorebilecegimiz" kosullar:
                //  - yatay mesafe yakin (< 30 m → kamera fov icindeyiz)
                //  - irtifa makul (30-80 m → kamera focal length QR
                //    boyutunu ~%6+ olarak gorur)
                bool see = (dist < 30.0) && (alt > 25.0) && (alt < 90.0);

                if (see) {
                    QRDetectedEvent e;
                    e.qr_metni = mock_metni_;
                    // Frame merkezinde (uçak QR ustunde otonom)
                    e.cx = (int)(FW / 2 + jitter(rng));
                    e.cy = (int)(FH / 2 + jitter(rng));
                    // QR boyutu: alcak irtifa = buyuk, yuksek = kucuk
                    // 30 m'de ~%15, 80 m'de ~%6
                    float scale = 1.0f - (float)((alt - 30.0) / 50.0); // 1..0
                    if (scale < 0.4f) scale = 0.4f;
                    e.w = (int)(FW * 0.06f * (1.0f + scale * 1.5f));
                    e.h = e.w;
                    e.frame_w = FW;
                    e.frame_h = FH;
                    e.confidence = 0.85f;
                    bus_.publish(e);
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(100)); // 10 Hz
        }
    }
};