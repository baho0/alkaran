#pragma once

#include "../../../third_party/json.hpp"
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"
#include <mutex>
#include <string>
#include <iostream>

struct TelemetryData
{
    double latitude = 0.0;
    double longitude = 0.0;
    // Kalkis noktasina gore (goreli) irtifa - GCS bu degeri gosterir.
    double relative_altitude = 0.0;
    // Deniz seviyesine gore (AMSL/absolute) irtifa.
    double absolute_altitude = 0.0;
    double battery = 0.0;
    std::string status = "UNKNOWN";
    double yaw = 0.0;
    double pitch = 0.0;
    double roll = 0.0;
    double speed = 0.0;
    int num_satellites = 0;
    std::string flight_mode = "UNKNOWN";
};

struct HealthData
{
    bool is_gyrometer_calibration_ok = false;
    bool is_accelerometer_calibration_ok = false;
    bool is_magnetometer_calibration_ok = false;
    bool is_local_position_ok = false;
    bool is_global_position_ok = false;
    bool is_home_position_ok = false;
    bool is_armable = false;
};

// Telemetri geri cagrilari (MAVSDK thread'leri) ile GCS gonderim thread'i ayni
// veriye erisir. Tum okuma/yazma tek bir mutex arkasinda yapilir; aksi halde
// nlohmann::json uzerinde eszamanli yazma/dump veri yarisi ve cokme uretir.
class GCSMessageHandler {
public:
    GCSMessageHandler(EventBus& bus): bus(bus) {
        std::lock_guard<std::mutex> lock(mutex_);
        rebuildMessageLocked();
    }
    ~GCSMessageHandler() = default;

    // Telemetriyi kilit altinda gunceller: updater(TelemetryData&) seklinde.
    template <typename Updater>
    void updateTelemetry(Updater updater) {
        std::lock_guard<std::mutex> lock(mutex_);
        updater(telemetryData);
        rebuildMessageLocked();
    }

    // Health verisini kilit altinda gunceller: updater(HealthData&) seklinde.
    template <typename Updater>
    void updateHealth(Updater updater) {
        std::lock_guard<std::mutex> lock(mutex_);
        updater(healthData);
        rebuildMessageLocked();
    }

    // Gonderime hazir JSON'un anlik kopyasi. Kilit altinda dump edilir, boylece
    // cagiran taraf paylasilan json'a hic dokunmaz.
    std::string getMessageString() const {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            return messageJson.dump();
        } catch (const std::exception& e) {
            std::cerr << "GCSMessageHandler: Failed to serialize telemetry message: "
                      << e.what() << "\n";
            return "{}";
        }
    }

    TelemetryData getTelemetrySnapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return telemetryData;
    }

    HealthData getHealthSnapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return healthData;
    }

private:
    void rebuildMessageLocked() {
        // Telemetry
        messageJson["telemetry"]["lat"] = telemetryData.latitude;
        messageJson["telemetry"]["lon"] = telemetryData.longitude;
        messageJson["telemetry"]["alt"] = telemetryData.relative_altitude;
        messageJson["telemetry"]["alt_amsl"] = telemetryData.absolute_altitude;
        messageJson["telemetry"]["battery"] = telemetryData.battery;
        messageJson["telemetry"]["speed"] = telemetryData.speed;
        messageJson["telemetry"]["status"] = telemetryData.status;
        messageJson["telemetry"]["yaw"] = telemetryData.yaw;
        messageJson["telemetry"]["pitch"] = telemetryData.pitch;
        messageJson["telemetry"]["roll"] = telemetryData.roll;
        messageJson["telemetry"]["flight_mode"] = telemetryData.flight_mode;
        messageJson["telemetry"]["num_satellites"] = telemetryData.num_satellites;

        // Health
        messageJson["health"]["is_gyrometer_calibration_ok"] = healthData.is_gyrometer_calibration_ok;
        messageJson["health"]["is_accelerometer_calibration_ok"] = healthData.is_accelerometer_calibration_ok;
        messageJson["health"]["is_magnetometer_calibration_ok"] = healthData.is_magnetometer_calibration_ok;
        messageJson["health"]["is_local_position_ok"] = healthData.is_local_position_ok;
        messageJson["health"]["is_global_position_ok"] = healthData.is_global_position_ok;
        messageJson["health"]["is_home_position_ok"] = healthData.is_home_position_ok;
        messageJson["health"]["is_armable"] = healthData.is_armable;
    }

    mutable std::mutex mutex_;
    nlohmann::json messageJson;
    TelemetryData telemetryData;
    HealthData healthData;
    EventBus& bus;
};
