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
#include <exception>

class GCSParser {
public:
    GCSParser(EventBus& bus, const MissionConfig& missionConfig) : bus(bus) {
        this->commandHandler = std::make_unique<GCSCommandHandler>(bus);
        this->missionHandler = std::make_unique<GCSMissionHandler>(bus, missionConfig);
        this->rawMissionHandler = std::make_unique<GCSRawMissionHandler>(bus);
        this->configHandler = std::make_unique<GCSConfigHandler>(bus);
    }

    void parseData(const std::string& data) {
        try {
            nlohmann::json jsonData = nlohmann::json::parse(data);
            handleJsonData(jsonData);

        } catch (const nlohmann::json::parse_error& e) {
            std::cerr << "GCSParser: JSON parse error: " << e.what() << "\n";
        } catch (const nlohmann::json::exception& e) {
            std::cerr << "GCSParser: JSON error: " << e.what() << "\n";
        } catch (const std::exception& e) {
            std::cerr << "GCSParser: Error while processing GCS data: " << e.what() << "\n";
        }
    }

    void handleJsonData(const nlohmann::json& jsonData) {
        if (!jsonData.is_object()) {
            std::cerr << "GCSParser: Top-level JSON is not an object, ignoring.\n";
            return;
        }

        if (jsonData.contains("server_data")) {
            // Process serverData as needed
        }
        // Her bolum kendi try/catch'i icinde islenir: bozuk bir "command"
        // ayni mesajdaki gecerli "mission" bolumunu dusurmesin.
        dispatch("command", jsonData, [this](const nlohmann::json& command) {
            if (commandHandler) {
                commandHandler->handleCommand(command);
            }
        });
        dispatch("mission", jsonData, [this](const nlohmann::json& mission) {
            if (missionHandler) {
                missionHandler->handleMission(mission);
            }
        });
        dispatch("config", jsonData, [this](const nlohmann::json& config) {
            if (configHandler) {
                configHandler->handleConfig(config);
            }
        });
        dispatch("raw_mission", jsonData, [this](const nlohmann::json& rawMission) {
            if (rawMissionHandler) {
                rawMissionHandler->handleMission(rawMission);
            }
        });
    }

private:
    template <typename Handler>
    void dispatch(const char* key, const nlohmann::json& jsonData, Handler handler) {
        if (!jsonData.contains(key)) {
            return;
        }
        const nlohmann::json& section = jsonData[key];
        if (!section.is_object()) {
            std::cerr << "GCSParser: '" << key << "' must be a JSON object, ignoring.\n";
            return;
        }
        try {
            handler(section);
        } catch (const nlohmann::json::exception& e) {
            std::cerr << "GCSParser: JSON error in '" << key << "' section: " << e.what() << "\n";
        } catch (const std::exception& e) {
            std::cerr << "GCSParser: Error in '" << key << "' section: " << e.what() << "\n";
        } catch (...) {
            std::cerr << "GCSParser: Unknown error in '" << key << "' section.\n";
        }
    }

    EventBus& bus;
    std::unique_ptr<GCSCommandHandler> commandHandler;
    std::unique_ptr<GCSMissionHandler> missionHandler;
    std::unique_ptr<GCSRawMissionHandler> rawMissionHandler;
    std::unique_ptr<GCSConfigHandler> configHandler;
};
