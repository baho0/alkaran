#pragma once

#include "../../../third_party/json.hpp"
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"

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

    void updateMessage() {
        messageJson["telemetry"]["lat"] = telemetryData->latitude;
        messageJson["telemetry"]["lon"] = telemetryData->longitude;
        messageJson["telemetry"]["alt"] = telemetryData->altitude;
        messageJson["telemetry"]["battery"] = telemetryData->battery;
        messageJson["telemetry"]["speed"] = telemetryData->speed;
        messageJson["telemetry"]["status"] = telemetryData->status;
        messageJson["telemetry"]["yaw"] = telemetryData->yaw;
        messageJson["telemetry"]["pitch"] = telemetryData->pitch;
        messageJson["telemetry"]["roll"] = telemetryData->roll;
    }

    nlohmann::json& getMessageJson() {
        return messageJson;
    }

private:
    nlohmann::json messageJson;
    TelemetryData* telemetryData = new TelemetryData{};
    EventBus& bus;
    
};


