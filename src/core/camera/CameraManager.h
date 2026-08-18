#pragma once

#include <atomic>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "CameraBackend.h"
#include "GeoTag.h"
#include "../config/ConfigManager.h"
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"

// Fotograf cekme yoneticisi.
//
// Karenin nereden geldigi (Raspberry Pi seritli kamerasi ya da USB kamera)
// config'teki camera.type ile secilir ve bir ICameraBackend'in arkasinda kalir.
// Kuyruk, telemetri takibi, GPS EXIF gomme ve olay yayini hangi kamera secilirse
// secilsin burada, tek bir yerde yapilir - yani her iki kamerada da fotograflar
// AYNI sekilde geotag'lenir.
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

    // Kamerayi kapatir ve is parcacigini durdurur.
    void stop();

    // Cihaz/surec ayakta mi (isinma devam ediyor olabilir).
    bool isCameraRunning() const { return _backend && _backend->isRunning(); }

    // Goruntu akiyor ve pozlama yakinsadi: cekim istegi aninda islenir.
    bool isCameraReady() const { return _backend && _backend->isReady(); }

private:
    struct CaptureRequest {
        int waypoint_index = -1;
        std::string mission_id;
    };

    std::unique_ptr<ICameraBackend> makeBackend();

    void workerLoop();
    void processRequest(const CaptureRequest& request);

    // --- telemetri ---
    void subscribeTelemetry();
    GeoTag currentGeoTag() const;

    EventBus& _bus;
    CameraConfig _config;
    std::unique_ptr<ICameraBackend> _backend;

    std::thread _worker;
    std::atomic<bool> _running{false};
    mutable std::mutex _queue_mutex;
    std::condition_variable _queue_cv;
    std::deque<CaptureRequest> _queue;

    // Kamera geri cagrilarindan gelen son telemetri.
    mutable std::mutex _geo_mutex;
    GeoTag _geo;
    bool _have_position = false;

    bool _warned_no_exif = false;
};
