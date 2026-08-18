#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "CameraBackend.h"
#include "../config/ConfigManager.h"

// UVC uyumlu USB kamera icin V4L2 tabanli arka uc.
//
// NEDEN HARICI SUREC DEGIL (ffmpeg/fswebcam): her cekimde bir surec calistirmak
// UVC cihazini her seferinde yeniden acar. Cihaz aciliminda kamera kendi
// pozlama/beyaz dengesini bastan yakinsatir; ilk kareler karanlik ya da yesil
// gelir ve ustune 1-3 saniye gecikme biner. Burada cihaz BIR KEZ acilir, akis
// bir yakalama is parcaciginda surekli tuketilir (kamera icindeki 3A boylece
// yakinsamis kalir) ve cekim yalnizca "bir sonraki kareyi diske yaz" demektir.
//
// Kareler surekli tuketilmezse tamponlar dolar ve elde kalan kare eskir; bir
// insansiz hava aracinda saniyeler once cekilmis bir kareye GPS gomer.
// Yakalama dongusunun surekli calismasinin asil sebebi budur.
class UsbCameraBackend : public ICameraBackend {
public:
    UsbCameraBackend(const CameraConfig& config, const std::atomic<bool>& appRunning);
    ~UsbCameraBackend() override;

    UsbCameraBackend(const UsbCameraBackend&) = delete;
    UsbCameraBackend& operator=(const UsbCameraBackend&) = delete;

    bool initialize() override;
    bool ensureRunning() override;
    void shutdown() override;
    bool isRunning() const override { return _fd >= 0 && !_device_error; }
    bool isReady() const override { return _ready; }
    bool capture(std::string& outPath, std::string& error) override;
    std::string describe() const override;

private:
    struct MappedBuffer {
        void* start = nullptr;
        std::size_t length = 0;
    };

    // --- cihaz yasam dongusu ---
    bool openDevice(std::string& error);
    bool negotiateFormat(std::string& error);
    bool trySetFormat(std::uint32_t fourcc, std::string& error);
    void applyFrameRate();
    bool mapBuffers(std::string& error);
    bool startStreaming(std::string& error);
    void teardown();

    // --- yakalama ---
    void grabLoop();

    // --- diske yazma ---
    bool writeFrame(const std::vector<std::uint8_t>& frame, const std::string& path,
                    std::string& error) const;
    static bool writeMjpeg(const std::vector<std::uint8_t>& frame, const std::string& path,
                           std::string& error);
    bool writeYuyvAsJpeg(const std::vector<std::uint8_t>& frame, const std::string& path,
                         std::string& error) const;

    static std::string autodetectDevice();

    CameraConfig _config;
    const std::atomic<bool>& _app_running;

    std::string _device;
    int _fd = -1;
    std::uint32_t _pixel_format = 0;
    int _actual_width = 0;
    int _actual_height = 0;
    std::vector<MappedBuffer> _buffers;

    std::thread _grabber;
    std::atomic<bool> _grabbing{false};
    std::atomic<bool> _ready{false};
    std::atomic<bool> _device_error{false};

    // Yakalama dongusu her kareyi kopyalamaz; yalnizca bir cekim beklerken
    // (_want_frame) kopyalar. Aksi halde 30 fps'te bosuna onlarca MB/s
    // kopyalanirdi.
    mutable std::mutex _frame_mutex;
    std::condition_variable _frame_cv;
    bool _want_frame = false;
    bool _frame_ready = false;
    std::vector<std::uint8_t> _frame;

    int _next_index = 0;
    int _open_failures = 0;
};
