#pragma once

#include "../../../third_party/json.hpp"
#include <iostream>
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"

class GCSConfigHandler {
public:
    GCSConfigHandler(EventBus& bus) : bus(bus) {}
    ~GCSConfigHandler() = default;

    void handleConfig(const nlohmann::json& configJson) {
        std::cout << "GCSConfigHandler: Handling config update.\n";
        if(configJson.contains("vehicle_type")) {
            std::string vehicleType = configJson["vehicle_type"];
            std::cout << "GCSConfigHandler: Updating vehicle type to " << vehicleType << "\n";
            bus.publish(VehicleTypeEvent{vehicleType});
        }
    }
private:
    EventBus& bus;
};