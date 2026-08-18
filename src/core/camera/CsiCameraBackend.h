#pragma once

#include <atomic>
#include <ctime>
#include <string>
#include <vector>

#include <sys/types.h>

#include "CameraBackend.h"
#include "../config/ConfigManager.h"

// Raspberry Pi seritli kamerasi (CSI, orn. Camera Module 3 / IMX708) icin
// rpicam-still tabanli arka uc.
//
// SOGUK BASLATMA YOK: her fotograf icin rpicam-still calistirmak surec baslatma
// + libcamera init + sensor prob + tuning yukleme + 3A (pozlama/beyaz dengesi)
// yakinsamasi demektir; toplam 2-5 saniye ve ilk kareler yanlis pozlanmis olur.
// Bunun yerine rpicam-still bir kez "--signal" modunda baslatilir ve acik kalir:
// sensor akmaya devam eder, 3A yakinsamistir. Her cekim yalnizca bir SIGUSR1
// gonderimidir.
class CsiCameraBackend : public ICameraBackend {
public:
    CsiCameraBackend(const CameraConfig& config, const std::atomic<bool>& appRunning);
    ~CsiCameraBackend() override;

    CsiCameraBackend(const CsiCameraBackend&) = delete;
    CsiCameraBackend& operator=(const CsiCameraBackend&) = delete;

    bool initialize() override;
    bool ensureRunning() override;
    void shutdown() override;
    bool isRunning() const override { return _camera_pid > 0; }
    bool isReady() const override { return _camera_ready; }
    bool capture(std::string& outPath, std::string& error) override;
    std::string describe() const override;

private:
    bool spawnCamera();
    void terminateCamera();
    bool cameraAlive();
    pid_t forkChild(const std::vector<std::string>& args) const;
    std::vector<std::string> buildCameraArgs() const;
    std::string resolveBinary() const;

    // --- teshis ---
    void logDiagnostics();
    std::string readLogTail(off_t from, size_t maxBytes) const;
    off_t logSize() const;

    std::string findNewPhoto(std::time_t notBefore) const;
    static bool isJpegComplete(const std::string& path, off_t& size);

    CameraConfig _config;
    const std::atomic<bool>& _app_running;

    std::string _binary;
    std::string _log_path; // kamera surecinin kendi ciktisi

    std::atomic<pid_t> _camera_pid{-1};
    std::atomic<bool> _camera_ready{false};
    int _spawn_failures = 0;
    int _last_status = 0; // son biten kamera surecinin waitpid durumu
    bool _diagnostics_logged = false;
    std::string _last_photo_path;
};
