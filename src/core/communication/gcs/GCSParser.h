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
        // {"raw_mission":{...}}\n{"command":{...}}
        
        std::string remaining = data;
        while (!remaining.empty()) {
            size_t start = remaining.find_first_not_of(" \t\r\n");
            if (start == std::string::npos) break;
            remaining = remaining.substr(start);
            if (remaining.empty() || remaining[0] != '{') break;
            int depth = 0;
            bool inString = false;
            bool escaped = false;
            size_t end = 0;
            for (size_t i = 0; i < remaining.size(); i++) {
                char c = remaining[i];
                if (escaped) { escaped = false; continue; }
                if (c == '\\') { escaped = true; continue; }
                if (c == '"') { inString = !inString; continue; }
                if (inString) continue;
                if (c == '{') depth++;
                if (c == '}') { depth--; if (depth == 0) { end = i + 1; break; } }
            }

            if (end == 0) {
                std::cerr << "GCSParser: Incomplete JSON, buffering...\n";
                break;
            }

            std::string oneJson = remaining.substr(0, end);
            remaining = remaining.substr(end);

            try {
                nlohmann::json jsonData = nlohmann::json::parse(oneJson);
                handleJsonData(jsonData);
            } catch (nlohmann::json::parse_error& e) {
                std::cerr << "GCSParser: JSON parse error: " << e.what() << "\n";
            }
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