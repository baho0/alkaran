#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../config/ConfigManager.h"
#include "../eventbus/EventBus.h"

// Yuk birakma servolarini surer.
//
// GCS'ten gelen {"type":"drop","drop_id":1} komutu DropRequestEvent'e cevrilir,
// buradaki is parcacigi da ilgili GPIO pinine servo darbesi gonderir. Esleme
// config.json'daki drop.servos listesinden gelir (varsayilan 1 -> GPIO 20,
// 2 -> GPIO 21).
//
// Tek komut tam bir dizidir: goz acilir, open_hold_ms (varsayilan 5 sn) boyunca
// acik tutulur, sonra kendiliginden kapanir. GCS'in ayrica kapatma komutu
// gondermesi gerekmez.
//
// AYRI IS PARCACIKLARI: dizi bastan sona ~6 saniye surer. Bu is GCS alma
// dongusunde yapilsaydi telemetri ve diger komutlar o sure boyunca dururdu.
//
// GPIO arka ucu derleme zamaninda secilir (lgpio > pigpio). Ikisi de yoksa sinif
// yine kurulur ama her istek "GPIO backend yok" hatasiyla reddedilir - sessizce
// basarili donup yuk birakilmadigini gizlemektense acikca hata vermek gerekir.
class DropManager {
public:
    DropManager(EventBus& bus, const DropConfig& config);
    ~DropManager();

    DropManager(const DropManager&) = delete;
    DropManager& operator=(const DropManager&) = delete;

    // GPIO'yu acar, is parcaciklarini baslatir ve DropRequestEvent'e abone olur.
    void start();

    // Darbeleri keser, GPIO'yu birakir ve is parcaciklarini durdurur.
    void stop();

    // GPIO gercekten acildi mi: false ise komutlar reddedilir.
    bool isReady() const { return _ready; }

    // Derlenen GPIO arka ucunun adi ("lgpio" / "pigpio" / "none").
    static const char* backendName();

private:
    // Her yuk gozu kendi is parcaciginda calisir. Gozler ayri servolar ve ayri
    // GPIO pinleri; tek kuyrukta seri calissalardi ikinci birakma birincinin
    // 6 saniyelik dizisini bekler, yani hedeften onlarca metre uzakta
    // gerceklesirdi.
    struct ServoRunner {
        explicit ServoRunner(const ServoConfig& config) : config(config) {}

        ServoConfig config;
        std::thread worker;

        std::mutex mutex;
        std::condition_variable cv;
        int pending_drops = 0;      // GCS'ten gelen, henuz islenmemis birakma istegi sayisi
        bool close_pending = false; // acilis kurulumu
        bool busy = false;          // dizi su an calisiyor
    };

    void runnerLoop(ServoRunner& runner);
    void runDropSequence(ServoRunner& runner);

    // Servoyu hedef darbeye surer, hareketi tamamlamasini bekler ve
    // yapilandirilmissa darbeyi keser.
    void moveTo(ServoRunner& runner, int pulse_us, int settle_ms, const char* what);

    // Beklerken kapanma istegi gelirse erken doner; true = sure doldu.
    bool sleepUnlessStopping(ServoRunner& runner, int ms);

    void publishResult(int drop_id, bool success, const std::string& message);
    ServoRunner* findRunner(int drop_id);
    std::string configuredIds() const;

    bool openGpio();
    void closeGpio();

    // pulse_us = 0 -> darbe kesilir, servo bosa gecer.
    bool setPulse(int gpio, int pulse_us, std::string& error);

    EventBus& _bus;
    DropConfig _config;

    std::vector<std::unique_ptr<ServoRunner>> _runners;
    std::atomic<bool> _running{false};
    std::atomic<bool> _ready{false};

    // lgpio'da lgGpiochipOpen handle'i, pigpio'da yalnizca "acildi" isareti.
    int _chip_handle = -1;
};
