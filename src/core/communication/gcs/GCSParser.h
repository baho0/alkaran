#pragma once

#include "../../../third_party/json.hpp"
#include <string>
#include <iostream>
#include "../../eventbus/Events.h"
#include "../../eventbus/EventBus.h"

class GCSParser {
public:
    GCSParser(EventBus& bus) : bus(bus) {}

    void parseData(const std::string& data) {
        try {
            nlohmann::json jsonData = nlohmann::json::parse(data);
            handleJsonData(jsonData);

        } catch (nlohmann::json::parse_error& e) {
            std::cerr << "GCSParser: JSON parse error: " << e.what() << "\n";
        }
    }

    void handleJsonData(const nlohmann::json& jsonData) {
        if(jsonData.contains("server_data")){
            nlohmann::json serverData = jsonData["server_data"];
            // Process serverData as needed
        }
        if(jsonData.contains("command")){
            nlohmann::json command = jsonData["command"];
            if(command.contains("type")){
                std::string commandType = command["type"];

                // Takeoff Command
                if(commandType == "takeoff"){
                    if(command.contains("altitude")){
                        double altitude = command["altitude"];
                        std::cout << "GCSParser: Received takeoff command with altitude " << altitude << "\n";
                        bus.publish(TakeoffRequestEvent{altitude});
                    }
                }
                // Arm Command
                else if(commandType == "arm"){
                    std::cout << "GCSParser: Received arm command\n";
                    bus.publish(ArmRequestEvent{});
                }

            }
        }
    }

private:
    EventBus& bus;
};