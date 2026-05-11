#pragma once
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include <thread>
#include <atomic>
#include <mutex>
#include <random>
#include <chrono>
#include <iostream>

class MockDetector {
public:
    MockDetector(EventBus& bus) : bus_(bus), running_(false) {}
    ~MockDetector() { stop(); }

    // SITL testinde elle çağırırsın: hangi takımı "görüyor" olsun
    void setTarget(int team_id) {
        std::lock_guard<std::mutex> lk(mtx_);
        target_id_  = team_id;
        has_target_ = (team_id > 0);
        std::cout << "[MockDetector] Hedef set: T" << team_id << "\n";
    }

    void start() {
        if (running_) return;
        running_ = true;
        thread_ = std::thread([this]{ loop(); });
        std::cout << "[MockDetector] Baslatildi (10 Hz)\n";
    }

    void stop() {
        if (!running_) return;
        running_ = false;
        if (thread_.joinable()) thread_.join();
    }

private:
    EventBus&          bus_;
    std::atomic<bool>  running_;
    std::thread        thread_;
    std::mutex         mtx_;
    int                target_id_  = 0;
    bool               has_target_ = false;

    static constexpr int FW = 640, FH = 480; // kamera çözünürlüğü

    void loop() {
        std::mt19937 rng(42);
        // Merkez civarında ±20px titreme — gerçekçi tracker davranışı
        std::uniform_real_distribution<float> jitter(-20.f, 20.f);

        while (running_) {
            {
                std::lock_guard<std::mutex> lk(mtx_);
                if (has_target_) {
                    DetectionEvent ev;
                    ev.target_team_id = target_id_;
                    // Hedef frame merkezinde, şartname %5 koşulunu sağlıyor
                    ev.cx      = FW / 2.0f + jitter(rng);
                    ev.cy      = FH / 2.0f + jitter(rng);
                    ev.w       = FW * 0.08f;   // frame'in %8'i — %5 limitinin üstünde
                    ev.h       = FH * 0.08f;
                    ev.confidence  = 0.92f;
                    ev.frame_w = FW;
                    ev.frame_h = FH;
                    bus_.publish(ev);
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100)); // 10 Hz
        }
    }
};