#include "CameraManager.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sstream>

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

constexpr const char* kFilePattern = "alkaran_%05d.jpg";

std::vector<std::string> splitArgs(const std::string& text) {
    std::vector<std::string> args;
    std::istringstream stream(text);
    std::string token;
    while (stream >> token) {
        args.push_back(token);
    }
    return args;
}

bool commandExists(const std::string& name) {
    const char* path_env = ::getenv("PATH");
    if (path_env == nullptr) {
        return false;
    }
    std::istringstream stream(path_env);
    std::string dir;
    while (std::getline(stream, dir, ':')) {
        if (dir.empty()) {
            continue;
        }
        if (::access((dir + "/" + name).c_str(), X_OK) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

CameraManager::CameraManager(EventBus& bus, const CameraConfig& config)
    : _bus(bus), _config(config) {}

CameraManager::~CameraManager() {
    stop();
}

std::string CameraManager::resolveBinary() const {
    if (!_config.binary.empty()) {
        return _config.binary;
    }
    // Bookworm ve sonrasi rpicam-still, Bullseye libcamera-still kullanir.
    if (commandExists("rpicam-still")) {
        return "rpicam-still";
    }
    if (commandExists("libcamera-still")) {
        return "libcamera-still";
    }
    return {};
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

    _binary = resolveBinary();
    if (_binary.empty()) {
        std::cerr << "CameraManager: Neither rpicam-still nor libcamera-still found in PATH. "
                     "Camera disabled.\n";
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

    std::cout << "CameraManager: Using " << _binary << " at " << _config.width << "x"
              << _config.height << ", output '" << _config.output_dir << "'.\n";
}

void CameraManager::stop() {
    if (_running.exchange(false)) {
        _queue_cv.notify_all();
        if (_worker.joinable()) {
            _worker.join();
        }
    }
    terminateCamera();
}

void CameraManager::subscribeTelemetry() {
    _bus.subscribe<PositionEvent>([this](const PositionEvent& event) {
        std::lock_guard<std::mutex> lock(_geo_mutex);
        _geo.latitude = event.latitude;
        _geo.longitude = event.longitude;
        _geo.altitude_m = event.altitude;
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

// rpicam-still %05d sayacini her calistirmada 0'dan baslatir. Kamera sureci
// yeniden baslatilirsa (ya da uygulama yeniden acilirsa) bu, onceki
// fotograflarin uzerine yazar. Var olan en yuksek indeksi bulup --framestart
// ile devam ettiriyoruz.
int CameraManager::nextFrameIndex() const {
    std::error_code ec;
    fs::directory_iterator it(_config.output_dir, ec);
    if (ec) {
        return 0;
    }

    int highest = -1;
    for (const auto& entry : it) {
        const std::string name = entry.path().filename().string();
        int index = 0;
        if (std::sscanf(name.c_str(), "alkaran_%d.jpg", &index) == 1 && index > highest) {
            highest = index;
        }
    }
    return highest + 1;
}

std::vector<std::string> CameraManager::buildCameraArgs() const {
    const std::string output = (fs::path(_config.output_dir) / kFilePattern).string();

    std::vector<std::string> args{
        _binary,
        "--signal",            // SIGUSR1 = cek, SIGUSR2 = cik
        "--timeout", "0",      // sinirsiz calis
        "--nopreview",         // ekran yok (headless)
        "--output", output,
        "--framestart", std::to_string(nextFrameIndex()),
        "--width", std::to_string(_config.width),
        "--height", std::to_string(_config.height),
        "--quality", std::to_string(_config.quality),
    };

    // Otofokus: havadan cekimde varsayilan sabit sonsuz odak. Otofokus her
    // cekimde odak aramasi yapip hem gecikme ekler hem de kare kacirabilir.
    if (_config.autofocus_mode == "manual") {
        args.push_back("--autofocus-mode");
        args.push_back("manual");
        args.push_back("--lens-position");
        args.push_back(std::to_string(_config.lens_position));
    } else {
        args.push_back("--autofocus-mode");
        args.push_back(_config.autofocus_mode);
    }

    // Onizlemeyi de tam cozunurlukte tutarsak cekim aninda sensor mod degisimi
    // olmaz - en dusuk cekim gecikmesi, karsiliginda daha fazla ISP yuku.
    if (_config.full_res_preview) {
        args.push_back("--viewfinder-width");
        args.push_back(std::to_string(_config.width));
        args.push_back("--viewfinder-height");
        args.push_back(std::to_string(_config.height));
    }

    for (const auto& extra : splitArgs(_config.extra_args)) {
        args.push_back(extra);
    }
    return args;
}

bool CameraManager::spawnCamera() {
    const std::vector<std::string> args = buildCameraArgs();

    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& arg : args) {
        argv.push_back(const_cast<char*>(arg.c_str()));
    }
    argv.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        std::cerr << "CameraManager: fork failed: " << std::strerror(errno) << "\n";
        return false;
    }

    if (pid == 0) {
        // --- cocuk surec ---
        // Kendi surec grubuna al: kapatirken tum grubu durdurabilelim.
        ::setpgid(0, 0);

        // Miras alinan dosya tanimlayicilarini kapat. Aksi halde GCS dinleme
        // soketi kamera surecine sizar; kamera bizden uzun yasarsa port bagli
        // kalir ve yeniden baslatma bind hatasi alir.
        const long max_fd = ::sysconf(_SC_OPEN_MAX);
        for (int fd = 3; fd < static_cast<int>(max_fd > 0 ? max_fd : 1024); ++fd) {
            ::close(fd);
        }

        // Kamera ciktisi kendi logunda kalsin, uygulama loglarini bogmasin.
        const int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            ::dup2(devnull, STDOUT_FILENO);
            ::dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                ::close(devnull);
            }
        }

        ::execvp(argv[0], argv.data());
        ::_exit(127); // execvp yalnizca hata durumunda doner
    }

    // --- ebeveyn ---
    _camera_pid = pid;
    _camera_ready = false;

    // Sensorun akmaya baslamasi ve 3A'nin (pozlama/beyaz dengesi) yakinsamasi
    // icin isinma beklemesi. Bu bekleme YALNIZCA bir kez, baslangicta yapilir -
    // her fotografta degil; soguk baslatmadan kacinmanin bedeli budur.
    const auto warmup = std::chrono::milliseconds(
        std::min(2000, std::max(200, _config.startup_timeout_ms)));
    const auto deadline = std::chrono::steady_clock::now() + warmup;
    while (std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!cameraAlive()) {
            std::cerr << "CameraManager: Camera process exited during startup. Check that the "
                         "camera is connected and enabled (try: " << _binary << " --list-cameras).\n";
            return false;
        }
    }

    _camera_ready = true;
    std::cout << "CameraManager: Camera warm and streaming (pid " << pid
              << "), captures will not cold-start.\n";
    return true;
}

bool CameraManager::cameraAlive() {
    const pid_t pid = _camera_pid;
    if (pid <= 0) {
        return false;
    }
    int status = 0;
    const pid_t result = ::waitpid(pid, &status, WNOHANG);
    if (result == 0) {
        return true; // hala calisiyor
    }
    if (result == pid) {
        _camera_pid = -1; // temizlendi
        _camera_ready = false;
        return false;
    }
    if (result < 0 && errno == ECHILD) {
        _camera_pid = -1;
        _camera_ready = false;
        return false;
    }
    return true;
}

void CameraManager::terminateCamera() {
    _camera_ready = false;
    const pid_t pid = _camera_pid.exchange(-1);
    if (pid <= 0) {
        return;
    }

    ::kill(pid, SIGUSR2); // rpicam-still'in duzgun cikis sinyali
    for (int i = 0; i < 20; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (::waitpid(pid, nullptr, WNOHANG) == pid) {
            std::cout << "CameraManager: Camera process stopped.\n";
            return;
        }
    }

    ::kill(pid, SIGTERM);
    for (int i = 0; i < 10; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (::waitpid(pid, nullptr, WNOHANG) == pid) {
            return;
        }
    }

    ::kill(pid, SIGKILL);
    ::waitpid(pid, nullptr, 0);
}

// Kamerayi ayakta tutar. Basarisiz denemelerde geri cekilerek tekrar dener
// (2s, 4s, ... en fazla 30s) - bir kablo/izin sorununda surekli fork etmeyiz.
bool CameraManager::ensureCameraRunning() {
    if (cameraAlive()) {
        return true;
    }

    if (_spawn_failures > 0) {
        const int backoff_s = std::min(30, 1 << std::min(_spawn_failures, 5));
        for (int i = 0; i < backoff_s * 10 && _running; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!_running) {
            return false;
        }
    }

    if (spawnCamera()) {
        _spawn_failures = 0;
        return true;
    }

    terminateCamera();
    ++_spawn_failures;
    return false;
}

void CameraManager::workerLoop() {
    while (_running) {
        // Kamera her turun BASINDA ayaga kaldirilir: baslangicta hic beklemeden
        // isinir ve cokerse istek gelmesini beklemeden yeniden baslatilir.
        // Bir waypoint'e varildiginda kamera her zaman hazir olur.
        const bool camera_ready = ensureCameraRunning();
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

        if (!camera_ready && !ensureCameraRunning()) {
            _bus.publish(PhotoCaptureFailedEvent{request.waypoint_index, request.mission_id,
                                                 "camera process could not be started"});
            continue;
        }

        processRequest(request);
    }
}

void CameraManager::processRequest(const CaptureRequest& request) {
    const GeoTag tag = currentGeoTag();

    std::string path;
    std::string error;
    if (!triggerCapture(path, error)) {
        std::cerr << "CameraManager: Capture failed for waypoint " << request.waypoint_index << ": "
                  << error << "\n";
        _bus.publish(PhotoCaptureFailedEvent{request.waypoint_index, request.mission_id, error});
        return;
    }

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
    event.altitude = tag.altitude_m;
    event.geotagged = geotagged;
    _bus.publish(event);
}

bool CameraManager::triggerCapture(std::string& outPath, std::string& error) {
    const pid_t pid = _camera_pid;
    if (pid <= 0) {
        error = "camera process not running";
        return false;
    }

    // Dosya sistemi mtime cozunurlugu 1 saniye olabilir; bir saniye geri alarak
    // hemen sonra yazilan dosyayi kacirmiyoruz.
    const std::time_t not_before = std::time(nullptr) - 1;

    if (::kill(pid, SIGUSR1) != 0) {
        error = std::string("could not signal camera: ") + std::strerror(errno);
        return false;
    }

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(_config.capture_timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (!_running) {
            error = "shutting down";
            return false;
        }
        const std::string candidate = findNewPhoto(not_before);
        if (!candidate.empty()) {
            _last_photo_path = candidate;
            outPath = candidate;
            return true;
        }
        if (!cameraAlive()) {
            error = "camera process died during capture";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    error = "timed out waiting for the photo file";
    return false;
}

// Cikti klasorundeki, sinyalden sonra yazilmis ve tamamlanmis en yeni JPEG.
std::string CameraManager::findNewPhoto(std::time_t notBefore) const {
    std::error_code ec;
    fs::directory_iterator it(_config.output_dir, ec);
    if (ec) {
        return {};
    }

    std::string best;
    std::time_t best_mtime = 0;

    for (const auto& entry : it) {
        std::error_code entry_ec;
        if (!entry.is_regular_file(entry_ec) || entry_ec) {
            continue;
        }
        const std::string path = entry.path().string();
        if (entry.path().extension() != ".jpg") {
            continue;
        }
        if (path == _last_photo_path) {
            continue; // onceki cekimin dosyasi
        }

        struct stat st{};
        if (::stat(path.c_str(), &st) != 0 || st.st_mtime < notBefore) {
            continue;
        }
        if (st.st_mtime < best_mtime) {
            continue;
        }

        off_t size = 0;
        if (!isJpegComplete(path, size)) {
            continue; // hala yaziliyor
        }

        best = path;
        best_mtime = st.st_mtime;
    }

    return best;
}

// JPEG tam yazilmis mi: dosya sonunda EOI isareti (FFD9) olmali ve boyut iki
// olcum arasinda degismemeli.
bool CameraManager::isJpegComplete(const std::string& path, off_t& size) {
    struct stat first{};
    if (::stat(path.c_str(), &first) != 0 || first.st_size < 4) {
        return false;
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    struct stat second{};
    if (::stat(path.c_str(), &second) != 0 || second.st_size != first.st_size) {
        return false; // hala buyuyor
    }
    size = second.st_size;

    FILE* file = ::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return false;
    }
    unsigned char tail[2] = {0, 0};
    bool complete = false;
    if (::fseek(file, -2, SEEK_END) == 0 && ::fread(tail, 1, 2, file) == 2) {
        complete = (tail[0] == 0xFF && tail[1] == 0xD9);
    }
    ::fclose(file);
    return complete;
}
