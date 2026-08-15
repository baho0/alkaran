#include "DropManager.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <vector>

#include "../eventbus/Events.h"

#if defined(ALKARAN_HAVE_LGPIO)
#include <lgpio.h>
#elif defined(ALKARAN_HAVE_PIGPIO)
#include <pigpio.h>
#endif

namespace {

// Standart analog servolarin bekledigi cerceve hizi.
constexpr int kServoFrequencyHz = 50;

// Iki goz ayni anda hareket ettiginde ikisi de log yazar; ayri << cagrilari
// birbirine karisip satirlari okunmaz hale getirir. Satir tek parca kurulup
// kilit altinda yazilir.
std::mutex g_log_mutex;

void logLine(std::ostream& stream, const std::string& line) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    stream << line << "\n";
}

} // namespace

DropManager::DropManager(EventBus& bus, const DropConfig& config)
    : _bus(bus), _config(config) {}

DropManager::~DropManager() {
    stop();
}

const char* DropManager::backendName() {
#if defined(ALKARAN_HAVE_LGPIO)
    return "lgpio";
#elif defined(ALKARAN_HAVE_PIGPIO)
    return "pigpio";
#else
    return "none";
#endif
}

void DropManager::start() {
    if (!_config.enabled) {
        std::cout << "DropManager: Drop disabled in config, drop commands are a no-op.\n";
        return;
    }
    if (_config.servos.empty()) {
        std::cerr << "DropManager: No servos configured, drop commands will be rejected.\n";
    }

    // Esleme her durumda loglanir: yanlis pine kablolanmis bir duzenek ancak
    // burada yakalanir ve GPIO acilamadiginda da gorunur olmasi gerekir.
    for (const auto& servo : _config.servos) {
        std::cout << "DropManager: drop_id " << servo.drop_id << " -> GPIO " << servo.gpio
                  << " (closed " << servo.closed_pulse_us << " us, open " << servo.open_pulse_us
                  << " us, hold " << servo.open_hold_ms << " ms, travel " << servo.travel_ms
                  << " ms)\n";
    }

    if (openGpio()) {
        _ready = true;
        std::cout << "DropManager: GPIO ready via " << backendName() << " (chip " << _config.chip
                  << ").\n";
    } else {
        std::cerr << "DropManager: GPIO could not be initialised (backend: " << backendName()
                  << "). Drop commands will be REJECTED, the servo will not move.\n";
    }

    // GPIO acilamasa bile is parcaciklari ve abonelik kurulur: GCS "neden
    // birakmadi" cevabini alsin, istek sessizce kaybolmasin.
    _running = true;
    for (const auto& servo : _config.servos) {
        _runners.push_back(std::make_unique<ServoRunner>(servo));
    }
    for (auto& runner : _runners) {
        ServoRunner* raw = runner.get();
        raw->worker = std::thread([this, raw]() { runnerLoop(*raw); });
    }

    _bus.subscribe<DropRequestEvent>([this](const DropRequestEvent& event) {
        ServoRunner* runner = findRunner(event.drop_id);
        if (runner == nullptr) {
            publishResult(event.drop_id, false, "unknown drop_id, configured: " + configuredIds());
            return;
        }
        if (!_ready) {
            publishResult(event.drop_id, false,
                          std::string("GPIO not initialised (backend: ") + backendName() + ")");
            return;
        }

        bool accepted = false;
        {
            std::lock_guard<std::mutex> lock(runner->mutex);
            // Devam eden bir dizi varsa istek kuyruga ALINMAZ, reddedilir:
            // saniyeler sonra tetiklenecek bir birakma hedeften onlarca metre
            // uzakta gerceklesirdi.
            if (!runner->busy && !runner->drop_pending && !runner->close_pending) {
                runner->drop_pending = true;
                accepted = true;
            }
        }

        if (!accepted) {
            publishResult(event.drop_id, false, "a drop sequence is already running on this bay");
            return;
        }
        runner->cv.notify_one();
    });

    // Yuk gozunu bilinen bir konumda baslat: acilis aninda servonun nerede
    // durdugu belli degildir, gozun yarim acik kalmasi yuku dusurebilir.
    if (_ready && _config.close_on_start) {
        for (auto& runner : _runners) {
            {
                std::lock_guard<std::mutex> lock(runner->mutex);
                runner->close_pending = true;
            }
            runner->cv.notify_one();
        }
    }
}

void DropManager::stop() {
    if (_running.exchange(false)) {
        for (auto& runner : _runners) {
            runner->cv.notify_all();
        }
        for (auto& runner : _runners) {
            if (runner->worker.joinable()) {
                runner->worker.join();
            }
        }
    }
    _runners.clear();
    closeGpio();
}

void DropManager::runnerLoop(ServoRunner& runner) {
    while (_running) {
        bool do_close = false;
        bool do_drop = false;
        {
            std::unique_lock<std::mutex> lock(runner.mutex);
            runner.cv.wait(lock, [this, &runner]() {
                return !_running || runner.drop_pending || runner.close_pending;
            });
            if (!_running) {
                return;
            }
            do_close = runner.close_pending;
            do_drop = runner.drop_pending;
            runner.close_pending = false;
            runner.drop_pending = false;
            runner.busy = true;
        }

        if (do_close) {
            moveTo(runner, runner.config.closed_pulse_us, runner.config.travel_ms, "close");
        }
        if (do_drop) {
            runDropSequence(runner);
        }

        {
            std::lock_guard<std::mutex> lock(runner.mutex);
            runner.busy = false;
        }
    }
}

void DropManager::runDropSequence(ServoRunner& runner) {
    const ServoConfig& servo = runner.config;

    std::string error;
    if (!setPulse(servo.gpio, servo.open_pulse_us, error)) {
        publishResult(servo.drop_id, false, error);
        return;
    }

    // Yuk bu anda birakiliyor. GCS'i dizinin geri kalani boyunca bekletmeden
    // hemen bildir; kapanma arkada devam eder.
    publishResult(servo.drop_id, true,
                  "opened on GPIO " + std::to_string(servo.gpio) + " (" +
                      std::to_string(servo.open_pulse_us) + " us), closing in " +
                      std::to_string(servo.open_hold_ms) + " ms");

    // Goz acik kalirken darbe surekli gonderilir; kesilirse servo yuku
    // tasiyamaz ve kapak yaridan geri gelebilir.
    if (!sleepUnlessStopping(runner, servo.open_hold_ms)) {
        // Kapanis sirasinda surec kapaniyor; closeGpio() zaten darbeleri keser.
        return;
    }

    moveTo(runner, servo.closed_pulse_us, servo.travel_ms, "close");
}

void DropManager::moveTo(ServoRunner& runner, int pulse_us, int settle_ms, const char* what) {
    const ServoConfig& servo = runner.config;

    const std::string tag = "DropManager: drop_id " + std::to_string(servo.drop_id) + " - ";

    std::string error;
    if (!setPulse(servo.gpio, pulse_us, error)) {
        // Birakma zaten gerceklestigi icin GCS'e ikinci bir sonuc gonderilmez;
        // hata yalnizca loglanir.
        logLine(std::cerr, tag + "could not " + what + " - " + error);
        return;
    }

    // Servo darbeye anlik uymaz; hareket bitene kadar darbe surdurulmeli.
    if (!sleepUnlessStopping(runner, settle_ms)) {
        return;
    }

    if (servo.idle_after_move) {
        // Hareket bitti: darbeyi kes. Servo bosa gecer, ucus boyunca akim
        // cekmez ve titremez.
        std::string idle_error;
        if (!setPulse(servo.gpio, 0, idle_error)) {
            logLine(std::cerr, tag + "could not idle GPIO " + std::to_string(servo.gpio) + " - " +
                                   idle_error);
        }
    }

    logLine(std::cout, tag + what + " done on GPIO " + std::to_string(servo.gpio) + " (" +
                           std::to_string(pulse_us) + " us)");
}

bool DropManager::sleepUnlessStopping(ServoRunner& runner, int ms) {
    // Duz sleep_for kullanilsaydi stop() bir birakma dizisinin bitmesini
    // 6 saniye beklerdi.
    std::unique_lock<std::mutex> lock(runner.mutex);
    return !runner.cv.wait_for(lock, std::chrono::milliseconds(ms),
                               [this]() { return !_running; });
}

DropManager::ServoRunner* DropManager::findRunner(int drop_id) {
    for (auto& runner : _runners) {
        if (runner->config.drop_id == drop_id) {
            return runner.get();
        }
    }
    return nullptr;
}

std::string DropManager::configuredIds() const {
    std::string ids;
    for (const auto& servo : _config.servos) {
        if (!ids.empty()) {
            ids += ", ";
        }
        ids += std::to_string(servo.drop_id);
    }
    return ids.empty() ? "none" : ids;
}

void DropManager::publishResult(int drop_id, bool success, const std::string& message) {
    if (success) {
        logLine(std::cout, "DropManager: drop_id " + std::to_string(drop_id) + " - " + message);
    } else {
        logLine(std::cerr,
                "DropManager: drop_id " + std::to_string(drop_id) + " FAILED - " + message);
    }
    DropResultEvent result;
    result.drop_id = drop_id;
    result.success = success;
    result.message = message;
    _bus.publish(result);
}

// --- GPIO arka uclari ---

bool DropManager::openGpio() {
#if defined(ALKARAN_HAVE_LGPIO)
    // Pi 4 ve guncel Pi 5 cekirdeklerinde hatlar gpiochip0'da, eski Bookworm
    // Pi 5 cekirdeklerinde gpiochip4'te. Yapilandirilan cip acilamazsa
    // digerleri denenir: yanlis cip numarasi yuzunden birakma duzenegi olu
    // kalmasin.
    std::vector<int> candidates{_config.chip};
    for (int fallback : {0, 4}) {
        if (std::find(candidates.begin(), candidates.end(), fallback) == candidates.end()) {
            candidates.push_back(fallback);
        }
    }

    for (int chip : candidates) {
        const int handle = lgGpiochipOpen(chip);
        if (handle < 0) {
            std::cerr << "DropManager: lgGpiochipOpen(" << chip << ") failed: "
                      << lguErrorText(handle) << "\n";
            continue;
        }

        // Tum pinler alinabilmeli; yarim alinmis bir set ile calismak, bir
        // gozun hic acilmadiginin ucus sirasinda anlasilmasi demek olurdu.
        bool all_claimed = true;
        for (const auto& servo : _config.servos) {
            const int rc = lgGpioClaimOutput(handle, 0, servo.gpio, 0);
            if (rc < 0) {
                std::cerr << "DropManager: Could not claim GPIO " << servo.gpio << " on chip "
                          << chip << ": " << lguErrorText(rc) << "\n";
                all_claimed = false;
                break;
            }
        }

        if (!all_claimed) {
            for (const auto& servo : _config.servos) {
                lgGpioFree(handle, servo.gpio);
            }
            lgGpiochipClose(handle);
            continue;
        }

        _chip_handle = handle;
        _config.chip = chip;
        return true;
    }
    return false;

#elif defined(ALKARAN_HAVE_PIGPIO)
    // pigpio DMA/PWM donanimina dogrudan eriser: root gerekir ve Pi 5'te
    // calismaz.
    if (gpioInitialise() < 0) {
        std::cerr << "DropManager: gpioInitialise() failed - pigpio needs root and does not "
                     "support Raspberry Pi 5.\n";
        return false;
    }
    for (const auto& servo : _config.servos) {
        gpioSetMode(static_cast<unsigned>(servo.gpio), PI_OUTPUT);
        gpioServo(static_cast<unsigned>(servo.gpio), 0);
    }
    _chip_handle = 0;
    return true;

#else
    return false;
#endif
}

void DropManager::closeGpio() {
    if (_chip_handle < 0) {
        return;
    }
    _ready = false;

#if defined(ALKARAN_HAVE_LGPIO)
    for (const auto& servo : _config.servos) {
        lgTxServo(_chip_handle, servo.gpio, 0, kServoFrequencyHz, 0, 0);
        lgGpioFree(_chip_handle, servo.gpio);
    }
    lgGpiochipClose(_chip_handle);
#elif defined(ALKARAN_HAVE_PIGPIO)
    for (const auto& servo : _config.servos) {
        gpioServo(static_cast<unsigned>(servo.gpio), 0);
    }
    gpioTerminate();
#endif

    _chip_handle = -1;
}

bool DropManager::setPulse(int gpio, int pulse_us, std::string& error) {
#if defined(ALKARAN_HAVE_LGPIO)
    const int rc = lgTxServo(_chip_handle, gpio, pulse_us, kServoFrequencyHz, 0, 0);
    if (rc < 0) {
        error = "lgTxServo(GPIO " + std::to_string(gpio) + ", " + std::to_string(pulse_us) +
                " us) failed: " + lguErrorText(rc);
        return false;
    }
    return true;

#elif defined(ALKARAN_HAVE_PIGPIO)
    const int rc = gpioServo(static_cast<unsigned>(gpio), static_cast<unsigned>(pulse_us));
    if (rc < 0) {
        error = "gpioServo(GPIO " + std::to_string(gpio) + ", " + std::to_string(pulse_us) +
                " us) failed with code " + std::to_string(rc);
        return false;
    }
    return true;

#else
    (void)gpio;
    (void)pulse_us;
    error = "built without a GPIO backend (install liblgpio-dev and rebuild)";
    return false;
#endif
}
