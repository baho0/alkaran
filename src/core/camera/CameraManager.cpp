#include "CameraManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>

#include "CsiCameraBackend.h"
#include "UsbCameraBackend.h"

namespace fs = std::filesystem;

CameraManager::CameraManager(EventBus& bus, const CameraConfig& config)
    : _bus(bus), _config(config) {}

CameraManager::~CameraManager() {
    stop();
}

std::unique_ptr<ICameraBackend> CameraManager::makeBackend() {
    switch (_config.type) {
        case CameraType::USB:
            return std::make_unique<UsbCameraBackend>(_config, _running);
        case CameraType::CSI:
        default:
            return std::make_unique<CsiCameraBackend>(_config, _running);
    }
}

void CameraManager::start() {
    if (!_config.enabled) {
        std::cout << "CameraManager: Camera disabled in config, photo capture is a no-op.\n";
        return;
    }

    std::error_code ec;
    fs::create_directories(_config.output_dir, ec);
    if (ec) {
        std::cerr << "CameraManager: Could not create output dir '" << _config.output_dir
                  << "': " << ec.message() << ". Camera disabled.\n";
        _config.enabled = false;
        return;
    }

    _backend = makeBackend();
    if (!_backend->initialize()) {
        std::cerr << "CameraManager: "
                  << (_config.type == CameraType::USB ? "USB" : "CSI")
                  << " camera backend could not be initialised. Camera disabled.\n";
        _backend.reset();
        _config.enabled = false;
        return;
    }

    if (!exifSupportAvailable()) {
        std::cerr << "CameraManager: Built without exiv2 - photos will be saved but NOT "
                     "geotagged. Install libexiv2-dev and rebuild to enable EXIF GPS.\n";
    }

    subscribeTelemetry();

    _running = true;
    _worker = std::thread([this]() { workerLoop(); });

    std::cout << "CameraManager: Using " << _backend->describe() << ", output '"
              << _config.output_dir << "'.\n";
}

void CameraManager::stop() {
    if (_running.exchange(false)) {
        _queue_cv.notify_all();
        if (_worker.joinable()) {
            _worker.join();
        }
    }
    if (_backend) {
        _backend->shutdown();
    }
}

void CameraManager::subscribeTelemetry() {
    _bus.subscribe<PositionEvent>([this](const PositionEvent& event) {
        std::lock_guard<std::mutex> lock(_geo_mutex);
        _geo.latitude = event.latitude;
        _geo.longitude = event.longitude;
        // Fotograf etiketinde ve GCS'e giden mesajlarda goreli irtifa kullanilir.
        _geo.relative_altitude_m = event.relative_altitude;
        _have_position = true;
    });

    _bus.subscribe<AttitudeEvent>([this](const AttitudeEvent& event) {
        std::lock_guard<std::mutex> lock(_geo_mutex);
        _geo.yaw_deg = event.yaw;
        _geo.yaw_valid = true;
    });

    _bus.subscribe<GpsInfoEvent>([this](const GpsInfoEvent& event) {
        std::lock_guard<std::mutex> lock(_geo_mutex);
        _geo.num_satellites = event.num_satellites;
    });

    _bus.subscribe<PhotoCaptureRequestEvent>([this](const PhotoCaptureRequestEvent& event) {
        if (!_config.enabled) {
            std::cerr << "CameraManager: Photo requested but camera is disabled.\n";
            return;
        }
        {
            std::lock_guard<std::mutex> lock(_queue_mutex);
            // Kuyruk asla sinirsiz buyumemeli; kamera takilirsa en eskiyi at.
            if (_queue.size() >= 32) {
                std::cerr << "CameraManager: Capture queue full, dropping oldest request.\n";
                _queue.pop_front();
            }
            _queue.push_back(CaptureRequest{event.waypoint_index, event.mission_id});
        }
        _queue_cv.notify_one();
    });
}

GeoTag CameraManager::currentGeoTag() const {
    std::lock_guard<std::mutex> lock(_geo_mutex);
    GeoTag tag = _geo;
    tag.valid = _have_position;
    tag.utc = std::time(nullptr);
    return tag;
}

void CameraManager::workerLoop() {
    while (_running) {
        // Kamera her turun BASINDA ayaga kaldirilir: baslangicta hic beklemeden
        // isinir ve cokerse istek gelmesini beklemeden yeniden baslatilir.
        // Bir waypoint'e varildiginda kamera her zaman hazir olur.
        const bool camera_ready = _backend->ensureRunning();
        if (!_running) {
            break;
        }

        CaptureRequest request;
        bool have_request = false;
        {
            std::unique_lock<std::mutex> lock(_queue_mutex);
            // Zaman asimli bekleme: istek gelmese de periyodik olarak yukaridaki
            // saglik kontrolune donulur.
            _queue_cv.wait_for(lock, std::chrono::seconds(2),
                               [this]() { return !_queue.empty() || !_running; });
            if (!_running) {
                break;
            }
            if (!_queue.empty()) {
                request = _queue.front();
                _queue.pop_front();
                have_request = true;
            }
        }

        if (!have_request) {
            continue;
        }

        if (!camera_ready && !_backend->ensureRunning()) {
            // Started/Failed ciftini burada da koru: akis sunucusu her "begin"
            // icin bir kapanis bekler.
            _bus.publish(PhotoCaptureStartedEvent{request.waypoint_index, request.mission_id});
            _bus.publish(PhotoCaptureFailedEvent{request.waypoint_index, request.mission_id,
                                                 "camera could not be started"});
            continue;
        }

        processRequest(request);
    }
}

void CameraManager::processRequest(const CaptureRequest& request) {
    // Cekim bu noktada gercekten basliyor (kamera hazir, tetik birazdan
    // gidiyor). Fotograf akisi "begin" isaretini buradan tetikler.
    _bus.publish(PhotoCaptureStartedEvent{request.waypoint_index, request.mission_id});

    const GeoTag tag = currentGeoTag();

    std::string path;
    std::string error;
    if (!_backend->capture(path, error)) {
        std::cerr << "CameraManager: Capture failed for waypoint " << request.waypoint_index << ": "
                  << error << "\n";
        _bus.publish(PhotoCaptureFailedEvent{request.waypoint_index, request.mission_id, error});
        return;
    }

    // Geotag arka uctan bagimsizdir: CSI de olsa USB de olsa fotograf ayni
    // telemetriyle, ayni EXIF alanlarina etiketlenir.
    bool geotagged = false;
    std::string exif_error;
    if (writeGpsExif(path, tag, exif_error)) {
        geotagged = true;
    } else if (!_warned_no_exif || tag.valid) {
        std::cerr << "CameraManager: Photo saved but not geotagged (" << exif_error << ")\n";
        _warned_no_exif = true;
    }

    std::cout << "CameraManager: Captured " << path << " (waypoint " << request.waypoint_index
              << ", geotag " << (geotagged ? "ok" : "no") << ")\n";

    PhotoCapturedEvent event;
    event.path = path;
    event.waypoint_index = request.waypoint_index;
    event.mission_id = request.mission_id;
    event.latitude = tag.latitude;
    event.longitude = tag.longitude;
    event.altitude = tag.relative_altitude_m;
    event.geotagged = geotagged;
    _bus.publish(event);
}
