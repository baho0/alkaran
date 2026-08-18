#pragma once

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

// Fotograf kaynagi soyutlamasi.
//
// CameraManager kuyrugu, telemetriyi, geotag'i ve olaylari yonetir; kareyi
// uretip diske yazan kisim buradaki arka uctur. Boylece GPS EXIF gomme
// (bkz. CameraManager::processRequest) TEK bir yerde kalir ve hangi kamera
// secilirse secilsin ayni sekilde calisir.
//
// Iki arka uc da ayni sozu paylasir: cihaz BIR KEZ acilir ve acik kalir.
// Cekim yalnizca "zaten akan bir gorunt uden bir kare al" demektir; hicbir
// cekimde sensor/surec soguk baslatmaz.
class ICameraBackend {
public:
    virtual ~ICameraBackend() = default;

    // Tek seferlik dogrulama (binary ya da cihaz var mi, kullanilabilir mi).
    // false donerse kamera tamamen devre disi birakilir.
    virtual bool initialize() = 0;

    // Kamerayi ayakta tutar; kapaliysa ya da coktuyse yeniden baslatir.
    // Worker dongusunun her turunda cagrilir, saglikli durumda hemen doner.
    virtual bool ensureRunning() = 0;

    // Kamerayi kapatir; cihaz/surec serbest birakilir.
    virtual void shutdown() = 0;

    // Cihaz/surec ayakta mi (isinma devam ediyor olabilir).
    virtual bool isRunning() const = 0;

    // Goruntu akiyor ve pozlama yakinsadi: cekim aninda islenir.
    virtual bool isReady() const = 0;

    // Tek kare cek ve diske yaz. Basarida outPath yazilan dosyanin yoludur.
    virtual bool capture(std::string& outPath, std::string& error) = 0;

    // Log icin insan okunur tanim.
    virtual std::string describe() const = 0;
};

// Fotograf dosya adi kalibi. Iki arka uc da ayni kalibi kullanir: GCS ve akis
// tarafi hangi kamerayla cekildigini bilmek zorunda kalmaz.
inline constexpr const char* kPhotoFilePattern = "alkaran_%05d.jpg";

// Sayac her calistirmada 0'dan baslarsa onceki ucusun fotograflarinin uzerine
// yazilir. Klasordeki en yuksek indeksin bir fazlasindan devam edilir.
inline int nextPhotoIndex(const std::string& dir) {
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, ec);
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
