#pragma once

#include "../../../third_party/json.hpp"
#include <string>
#include <iostream>
#include "../../eventbus/Events.h"
#include "../../eventbus/EventBus.h"
#include <unordered_map>
#include "GCSCommandHandler.h"
#include "GCSMissionHandler.h"
#include "GCSConfigHandler.h"
#include "GCSRawMissionHandler.h"
#include <memory>

class GCSParser {
public:
    GCSParser(EventBus& bus) : bus(bus) {
        this->commandHandler = std::make_unique<GCSCommandHandler>(bus);
        this->missionHandler = std::make_unique<GCSMissionHandler>(bus);
        this->rawMissionHandler = std::make_unique<GCSRawMissionHandler>(bus);
    }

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
                commandHandler->handleCommand(command);
            }
        }
        if(jsonData.contains("mission")){
            nlohmann::json mission = jsonData["mission"];
            missionHandler->handleMission(mission);
        }
        if(jsonData.contains("config")){
            nlohmann::json config = jsonData["config"];
            configHandler->handleConfig(config);
        }
        if(jsonData.contains("raw_mission")){
            nlohmann::json rawMission = jsonData["raw_mission"];
            rawMissionHandler->handleMission(rawMission);
        }
    }

private:
    EventBus& bus;
    std::unique_ptr<GCSCommandHandler> commandHandler;
    std::unique_ptr<GCSMissionHandler> missionHandler;
    std::unique_ptr<GCSRawMissionHandler> rawMissionHandler;
    std::unique_ptr<GCSConfigHandler> configHandler;
};