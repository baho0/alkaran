#include "CsiCameraBackend.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

std::vector<std::string> splitArgs(const std::string& text) {
    std::vector<std::string> args;
    std::istringstream stream(text);
    std::string token;
    while (stream >> token) {
        args.push_back(token);
    }
    return args;
}

std::string describeExit(int status) {
    if (WIFEXITED(status)) {
        const int code = WEXITSTATUS(status);
        if (code == 127) {
            return "exit code 127 - execvp failed, binary not found or not executable";
        }
        return "exit code " + std::to_string(code);
    }
    if (WIFSIGNALED(status)) {
        return std::string("killed by signal ") + ::strsignal(WTERMSIG(status));
    }
    return "unknown wait status";
}

std::string joinArgs(const std::vector<std::string>& args) {
    std::string line;
    for (const auto& arg : args) {
        if (!line.empty()) {
            line += ' ';
        }
        line += arg;
    }
    return line;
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

CsiCameraBackend::CsiCameraBackend(const CameraConfig& config, const std::atomic<bool>& appRunning)
    : _config(config), _app_running(appRunning) {}

CsiCameraBackend::~CsiCameraBackend() {
    shutdown();
}

std::string CsiCameraBackend::resolveBinary() const {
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

std::string CsiCameraBackend::describe() const {
    std::ostringstream out;
    out << "CSI camera via " << _binary << " at " << _config.width << "x" << _config.height;
    return out.str();
}

bool CsiCameraBackend::initialize() {
    _binary = resolveBinary();
    if (_binary.empty()) {
        std::cerr << "CsiCameraBackend: Neither rpicam-still nor libcamera-still found in PATH.\n";
        return false;
    }

    // Kamera surecinin kendi ciktisi buraya yazilir. Surec cokerse libcamera'nin
    // gercek hata mesaji yalnizca burada gorunur - /dev/null'a atilirsa geriye
    // "oldu" bilgisinden baska bir sey kalmaz.
    _log_path = (fs::path(_config.output_dir) / "camera.log").string();
    std::ofstream truncate(_log_path, std::ios::trunc);
    if (!truncate) {
        std::cerr << "CsiCameraBackend: Could not open camera log '" << _log_path
                  << "'; camera output will be discarded.\n";
        _log_path.clear();
    }
    return true;
}

std::vector<std::string> CsiCameraBackend::buildCameraArgs() const {
    const std::string output = (fs::path(_config.output_dir) / kPhotoFilePattern).string();

    std::vector<std::string> args{
        _binary,
        "--signal",            // SIGUSR1 = cek, SIGUSR2 = cik
        "--timeout", "0",      // sinirsiz calis
        "--nopreview",         // ekran yok (headless)
        "--output", output,
        "--framestart", std::to_string(nextPhotoIndex(_config.output_dir)),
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

// Kamera surecinin bittigi noktadan sonrasini okur; hata mesaji log'un
// sonundadir, bastan degil.
std::string CsiCameraBackend::readLogTail(off_t from, size_t maxBytes) const {
    if (_log_path.empty()) {
        return {};
    }
    std::error_code ec;
    const auto size = static_cast<off_t>(fs::file_size(_log_path, ec));
    if (ec || size <= from) {
        return {};
    }

    off_t start = from;
    if (size - start > static_cast<off_t>(maxBytes)) {
        start = size - static_cast<off_t>(maxBytes);
    }

    std::ifstream file(_log_path, std::ios::binary);
    if (!file) {
        return {};
    }
    file.seekg(start);
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return text;
}

off_t CsiCameraBackend::logSize() const {
    if (_log_path.empty()) {
        return 0;
    }
    std::error_code ec;
    const auto size = static_cast<off_t>(fs::file_size(_log_path, ec));
    return ec ? 0 : size;
}

// Cocuk surec: cikti kamera loguna gider, miras alinan fd'ler kapatilir.
pid_t CsiCameraBackend::forkChild(const std::vector<std::string>& args) const {
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& arg : args) {
        argv.push_back(const_cast<char*>(arg.c_str()));
    }
    argv.push_back(nullptr);

    const char* log_path = _log_path.empty() ? "/dev/null" : _log_path.c_str();

    const pid_t pid = ::fork();
    if (pid < 0) {
        std::cerr << "CsiCameraBackend: fork failed: " << std::strerror(errno) << "\n";
        return -1;
    }
    if (pid > 0) {
        return pid;
    }

    // --- cocuk surec ---
    // Kendi surec grubuna al: kapatirken tum grubu durdurabilelim.
    ::setpgid(0, 0);

    // Uygulama cokerse (SIGKILL dahil) kamera de olsun. Aksi halde
    // "--timeout 0" ile calisan surec sonsuza dek yasar, kamerayi tutar ve
    // BIR SONRAKI calistirma "cannot acquire camera" ile aninda oler.
    ::prctl(PR_SET_PDEATHSIG, SIGUSR2);

    // Kamera ciktisi uygulama loglarini bogmasin ama kaybolmasin da: hata
    // ayiklanabilir tek yer burasi.
    int log_fd = ::open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (log_fd < 0) {
        log_fd = ::open("/dev/null", O_WRONLY);
    }
    if (log_fd >= 0) {
        ::dup2(log_fd, STDOUT_FILENO);
        ::dup2(log_fd, STDERR_FILENO);
    }

    // Miras alinan dosya tanimlayicilarini kapat (log fd'si dahil; 1 ve 2
    // zaten kopyalandi). Aksi halde GCS dinleme soketi kamera surecine sizar;
    // kamera bizden uzun yasarsa port bagli kalir ve yeniden baslatma bind
    // hatasi alir.
    const long max_fd = ::sysconf(_SC_OPEN_MAX);
    for (int fd = 3; fd < static_cast<int>(max_fd > 0 ? max_fd : 1024); ++fd) {
        ::close(fd);
    }

    ::execvp(argv[0], argv.data());
    ::_exit(127); // execvp yalnizca hata durumunda doner
}

// Kamera acilmiyorsa sebebini bir kez de olsa net soyle: hangi kameralari
// goruyoruz, log ne diyor.
void CsiCameraBackend::logDiagnostics() {
    const off_t before = logSize();
    const pid_t pid = forkChild({_binary, "--list-cameras"});
    if (pid <= 0) {
        return;
    }
    for (int i = 0; i < 50; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (::waitpid(pid, nullptr, WNOHANG) == pid) {
            break;
        }
    }
    ::kill(pid, SIGKILL);
    ::waitpid(pid, nullptr, WNOHANG);

    const std::string cameras = readLogTail(before, 2048);
    std::cerr << "CsiCameraBackend: --- " << _binary << " --list-cameras ---\n"
              << (cameras.empty() ? "(no output)\n" : cameras)
              << "CsiCameraBackend: ---------------------------------------\n"
                 "CsiCameraBackend: If cameras ARE listed above, the camera is fine and something "
                 "else blocks this process: another rpicam/libcamera process holding the sensor "
                 "(pgrep -a 'rpicam|libcamera'), or missing permissions - the user running "
                 "Alkaran must be in the 'video' group (id -nG) to open /dev/dma_heap and "
                 "/dev/media*.\n";
}

bool CsiCameraBackend::spawnCamera() {
    const std::vector<std::string> args = buildCameraArgs();
    const off_t log_before = logSize();

    if (!_log_path.empty()) {
        std::ofstream log(_log_path, std::ios::app);
        log << "\n=== alkaran: starting camera: " << joinArgs(args) << " ===\n";
    }

    const pid_t pid = forkChild(args);
    if (pid <= 0) {
        return false;
    }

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
            std::cerr << "CsiCameraBackend: Camera process exited during startup ("
                      << describeExit(_last_status) << ").\n"
                      << "CsiCameraBackend: Command was: " << joinArgs(args) << "\n";
            const std::string tail = readLogTail(log_before, 4096);
            if (tail.empty()) {
                std::cerr << "CsiCameraBackend: Camera produced no output (log: "
                          << (_log_path.empty() ? "disabled" : _log_path) << ").\n";
            } else {
                std::cerr << "CsiCameraBackend: --- camera output (" << _log_path << ") ---\n"
                          << tail << "CsiCameraBackend: --------------------------------\n";
            }
            if (!_diagnostics_logged) {
                _diagnostics_logged = true;
                logDiagnostics();
            }
            return false;
        }
    }

    _camera_ready = true;
    std::cout << "CsiCameraBackend: Camera warm and streaming (pid " << pid
              << "), captures will not cold-start.\n";
    return true;
}

bool CsiCameraBackend::cameraAlive() {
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
        _last_status = status;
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

void CsiCameraBackend::terminateCamera() {
    _camera_ready = false;
    const pid_t pid = _camera_pid.exchange(-1);
    if (pid <= 0) {
        return;
    }

    ::kill(pid, SIGUSR2); // rpicam-still'in duzgun cikis sinyali
    for (int i = 0; i < 20; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (::waitpid(pid, nullptr, WNOHANG) == pid) {
            std::cout << "CsiCameraBackend: Camera process stopped.\n";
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

void CsiCameraBackend::shutdown() {
    terminateCamera();
}

// Kamerayi ayakta tutar. Basarisiz denemelerde geri cekilerek tekrar dener
// (2s, 4s, ... en fazla 30s) - bir kablo/izin sorununda surekli fork etmeyiz.
bool CsiCameraBackend::ensureRunning() {
    if (cameraAlive()) {
        return true;
    }

    if (_spawn_failures > 0) {
        const int backoff_s = std::min(30, 1 << std::min(_spawn_failures, 5));
        std::cerr << "CsiCameraBackend: Retrying camera start in " << backoff_s << "s (attempt "
                  << (_spawn_failures + 1) << ").\n";
        for (int i = 0; i < backoff_s * 10 && _app_running; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!_app_running) {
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

bool CsiCameraBackend::capture(std::string& outPath, std::string& error) {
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
        if (!_app_running) {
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
std::string CsiCameraBackend::findNewPhoto(std::time_t notBefore) const {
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
bool CsiCameraBackend::isJpegComplete(const std::string& path, off_t& size) {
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
