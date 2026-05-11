#pragma once
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include <chrono>
#include <atomic>
#include <mutex>
#include <iostream>

class LockTracker {
public:
    explicit LockTracker(EventBus& bus, double lock_secs = 4.0)
        : bus_(bus), lock_secs_(lock_secs)
    {
        bus_.subscribe<DetectionEvent>([this](const DetectionEvent& e){
            onDetection(e);
        });
        std::cout << "[LockTracker] Hazir. Kilit suresi: "
                  << lock_secs_ << " sn\n";
    }

    // CompetitionLoop hangi takımı beklediğini söyler
    void setExpectedTarget(int team_id) {
        std::lock_guard<std::mutex> lk(mtx_);
        expected_id_ = team_id;
        resetState();
        std::cout << "[LockTracker] Beklenen hedef: T" << team_id << "\n";
    }

    void reset() {
        std::lock_guard<std::mutex> lk(mtx_);
        resetState();
    }

private:
    EventBus&  bus_;
    double     lock_secs_;
    std::mutex mtx_;

    int    expected_id_   = 0;
    bool   lock_started_  = false;
    double lock_elapsed_  = 0.0;
    std::chrono::steady_clock::time_point lock_start_;

    // Son geçerli bbox
    int last_cx_=0, last_cy_=0, last_w_=0, last_h_=0;

    void resetState() {
        lock_started_ = false;
        lock_elapsed_ = 0.0;
    }

    bool isBboxValid(const DetectionEvent& e) {
        // Şartname: hedef görüntünün yatay VEYA dikey ekseninde en az %5
        float pct_w = e.w / (float)e.frame_w;
        float pct_h = e.h / (float)e.frame_h;
        if (pct_w < 0.05f && pct_h < 0.05f) return false;

        // Hedef merkezi hedef vuruş alanında mı?
        // Şartname: %25 yatay, %10 dikey kenar bant dışı
        float rel_cx = e.cx / (float)e.frame_w;
        float rel_cy = e.cy / (float)e.frame_h;
        if (rel_cx < 0.25f || rel_cx > 0.75f) return false;
        if (rel_cy < 0.10f || rel_cy > 0.90f) return false;

        return true;
    }

    void onDetection(const DetectionEvent& e) {
        std::lock_guard<std::mutex> lk(mtx_);

        if (e.target_team_id != expected_id_ || expected_id_ == 0) return;

        if (!isBboxValid(e)) {
            // Hedef vuruş alanı dışına çıktı — sayacı sıfırla
            if (lock_started_) {
                std::cout << "[LockTracker] Bbox gecersiz, sayac sifirlandi\n";
                resetState();
            }
            return;
        }

        // Geçerli bbox — kaydet
        last_cx_ = (int)e.cx; last_cy_ = (int)e.cy;
        last_w_  = (int)e.w;  last_h_  = (int)e.h;

        if (!lock_started_) {
            lock_started_ = true;
            lock_start_   = std::chrono::steady_clock::now();
            std::cout << "[LockTracker] Kilit baslatildi T"
                      << expected_id_ << "\n";
            return;
        }

        lock_elapsed_ = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - lock_start_).count();

        if (lock_elapsed_ >= lock_secs_) {
            std::cout << "[LockTracker] KILIT TAMAMLANDI T"
                      << expected_id_ << " (" << lock_elapsed_ << " sn)\n";

            LockCompleteEvent ev;
            ev.target_team_id = expected_id_;
            ev.cx = last_cx_; ev.cy = last_cy_;
            ev.w  = last_w_;  ev.h  = last_h_;
            bus_.publish(ev);

            resetState();
            expected_id_ = 0; // bir sonraki setExpectedTarget'a kadar dur
        }
    }
};