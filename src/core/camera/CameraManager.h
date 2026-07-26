#pragma once

#include <atomic>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <sys/types.h>

#include "GeoTag.h"
#include "../config/ConfigManager.h"
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"

// Raspberry Pi Camera Module 3 Wide (IMX708) icin fotograf cekme yoneticisi.
//
// SOGUK BASLATMA YOK: her fotograf icin rpicam-still calistirmak surec baslatma
// + libcamera init + sensor prob + tuning yukleme + 3A (pozlama/beyaz dengesi)
// yakinsamasi demektir; toplam 2-5 saniye ve ilk kareler yanlis pozlanmis olur.
// Bunun yerine rpicam-still bir kez "--signal" modunda baslatilir ve acik kalir:
// sensor akmaya devam eder, 3A yakinsamistir. Her cekim yalnizca bir SIGUSR1
// gonderimidir.
//
// Cekim istekleri kuyruga alinir ve ayri bir is parcaciginda islenir; MAVSDK'nin
// gorev ilerleme geri cagrisi hicbir zaman blokleyemez.
class CameraManager {
public:
    CameraManager(EventBus& bus, const CameraConfig& config);
    ~CameraManager();

    CameraManager(const CameraManager&) = delete;
    CameraManager& operator=(const CameraManager&) = delete;

    // Olaylara abone olur, cikti klasorunu hazirlar ve kamerayi isitir.
    void start();

    // Kamera surecini kapatir ve is parcacigini durdurur.
    void stop();

    // Surec ayakta mi (isinma devam ediyor olabilir).
    bool isCameraRunning() const { return _camera_pid > 0; }

    // Sensor akiyor ve 3A yakinsadi: cekim istegi aninda islenir.
    bool isCameraReady() const { return _camera_ready; }

private:
    struct CaptureRequest {
        int waypoint_index = -1;
        std::string mission_id;
    };

    // --- kamera sureci ---
    bool ensureCameraRunning();
    bool spawnCamera();
    void terminateCamera();
    bool cameraAlive();
    pid_t forkChild(const std::vector<std::string>& args) const;
    std::vector<std::string> buildCameraArgs() const;
    int nextFrameIndex() const;
    std::string resolveBinary() const;

    // --- teshis ---
    void logDiagnostics();
    std::string readLogTail(off_t from, size_t maxBytes) const;
    off_t logSize() const;

    // --- cekim ---
    void workerLoop();
    void processRequest(const CaptureRequest& request);
    bool triggerCapture(std::string& outPath, std::string& error);
    std::string findNewPhoto(std::time_t notBefore) const;
    static bool isJpegComplete(const std::string& path, off_t& size);

    // --- telemetri ---
    void subscribeTelemetry();
    GeoTag currentGeoTag() const;

    EventBus& _bus;
    CameraConfig _config;
    std::string _binary;
    std::string _log_path; // kamera surecinin kendi ciktisi

    std::thread _worker;
    std::atomic<bool> _running{false};
    mutable std::mutex _queue_mutex;
    std::condition_variable _queue_cv;
    std::deque<CaptureRequest> _queue;

    std::atomic<pid_t> _camera_pid{-1};
    std::atomic<bool> _camera_ready{false};
    int _spawn_failures = 0;
    int _last_status = 0; // son biten kamera surecinin waitpid durumu
    bool _diagnostics_logged = false;
    std::string _last_photo_path;

    // Kamera geri cagrilarindan gelen son telemetri.
    mutable std::mutex _geo_mutex;
    GeoTag _geo;
    bool _have_position = false;

    bool _warned_no_exif = false;
};
