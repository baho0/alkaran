#pragma once

#include "../../../third_party/json.hpp"
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"
#include <mutex>

struct TelemetryData
{   
    double latitude = 0.0;
    double longitude = 0.0;
    double altitude = 0.0;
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
    bool is_level_calibration_ok = false;
    bool is_local_position_ok = false;
    bool is_global_position_ok = false;
    bool is_home_position_ok = false;
};

class GCSMessageHandler {
public:
    GCSMessageHandler(EventBus& bus): bus(bus) {
        messageJson["telemetry"] = {
            {"lat", telemetryData->latitude},
            {"lon", telemetryData->longitude},
            {"alt", telemetryData->altitude},
            {"battery", telemetryData->battery},
            {"speed", telemetryData->speed},
            {"status", telemetryData->status},
            {"yaw", telemetryData->yaw},
            {"pitch", telemetryData->pitch},
            {"roll", telemetryData->roll}
        };
    }
    ~GCSMessageHandler() = default;

    TelemetryData* getTelemetryData() {
        return telemetryData;
    }

    HealthData* getHealthData() {
        return &healthData;
    }

    void updateMessage() {
        std::lock_guard<std::mutex> lk(mtx_);
        messageJson["telemetry"]["lat"] = telemetryData->latitude;
        messageJson["telemetry"]["lon"] = telemetryData->longitude;
        messageJson["telemetry"]["alt"] = telemetryData->altitude;
        messageJson["telemetry"]["battery"] = telemetryData->battery;
        messageJson["telemetry"]["speed"] = telemetryData->speed;
        messageJson["telemetry"]["status"] = telemetryData->status;
        messageJson["telemetry"]["yaw"] = telemetryData->yaw;
        messageJson["telemetry"]["pitch"] = telemetryData->pitch;
        messageJson["telemetry"]["roll"] = telemetryData->roll;
        messageJson["telemetry"]["flight_mode"] = telemetryData->flight_mode;
        messageJson["telemetry"]["num_satellites"] = telemetryData->num_satellites;

        messageJson["health"]["is_gyrometer_calibration_ok"] = healthData.is_gyrometer_calibration_ok;
        messageJson["health"]["is_accelerometer_calibration_ok"] = healthData.is_accelerometer_calibration_ok;
        messageJson["health"]["is_magnetometer_calibration_ok"] = healthData.is_magnetometer_calibration_ok;
        messageJson["health"]["is_level_calibration_ok"] = healthData.is_level_calibration_ok;
        messageJson["health"]["is_local_position_ok"] = healthData.is_local_position_ok;
        messageJson["health"]["is_global_position_ok"] = healthData.is_global_position_ok;
        messageJson["health"]["is_home_position_ok"] = healthData.is_home_position_ok;
        messageJson["competition"] = compData_;
    }

    nlohmann::json getMessageJson() {
        std::lock_guard<std::mutex> lk(mtx_);
        return messageJson;
    }

    void setCompetitionData(const nlohmann::json& data) {
        std::lock_guard<std::mutex> lk(mtx_);
        compData_ = data;
    }

private:
    std::mutex mtx_;
    nlohmann::json messageJson;
    nlohmann::json compData_;
    TelemetryData telemetryDataStorage;
    TelemetryData* telemetryData = &telemetryDataStorage;
    HealthData healthData;
    EventBus& bus;
};