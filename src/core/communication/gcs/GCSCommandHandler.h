#pragma once

#include "../../../third_party/json.hpp"
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"
#include <unordered_map>
#include <functional>
#include <iostream>

class GCSCommandHandler {
    public:
        GCSCommandHandler(EventBus& bus) : bus(bus) {}
        ~GCSCommandHandler() = default;

        void handleCommand(const nlohmann::json& commandJson) {
            if(!commandJson.contains("type")) {
                std::cerr << "GCSCommandHandler: Command JSON does not contain 'type' field.\n";
                return;
            }
            std::cout << "GCSCommandHandler: Handling command: " << commandJson["type"] << "\n";
            commands[commandJson["type"]](commandJson);
        }
    private:
        EventBus& bus;
        std::unordered_map<std::string, std::function<void(const nlohmann::json&)>> commands{
            {"takeoff", [this](const nlohmann::json& cmd){ 
                if(cmd.contains("altitude")){
                    double altitude = cmd["altitude"];
                    std::cout << "GCSCommandHandler: Processing takeoff command with altitude " << altitude << "\n";
                    bus.publish(TakeoffRequestEvent{altitude});
                } else {
                    std::cerr << "GCSCommandHandler: Takeoff command missing 'altitude' field.\n";
                }
            }},
            {"arm", [this](const nlohmann::json& cmd){ 
                std::cout << "GCSCommandHandler: Processing arm command\n";
                bus.publish(ArmRequestEvent{});
            }},
            {"disarm", [this](const nlohmann::json& cmd){ 
                std::cout << "GCSCommandHandler: Processing disarm command\n";
                bus.publish(DisarmRequestEvent{});
            }},
            {"land", [this](const nlohmann::json& cmd){ 
                std::cout << "GCSCommandHandler: Processing land command\n";
                bus.publish(LandRequestEvent{});
            }},
            {"mission_upload", [this](const nlohmann::json& cmd){ 
                if(cmd.contains("mission_id")){
                    std::string mission_id = cmd["mission_id"];
                    std::cout << "GCSCommandHandler: Processing mission upload command for mission_id " << mission_id << "\n";
                    bus.publish(MissionUploadRequestEvent{mission_id});
                } else {
                    std::cerr << "GCSCommandHandler: Mission upload command missing 'mission_id' field.\n";
                }
            }},
            {"mission_start", [this](const nlohmann::json& cmd){ 
                if(cmd.contains("mission_id")){
                    std::string mission_id = cmd["mission_id"];
                    std::cout << "GCSCommandHandler: Processing mission start command for mission_id " << mission_id << "\n";
                    bus.publish(MissionStartRequestEvent{mission_id});
                } else {
                    std::cerr << "GCSCommandHandler: Mission start command missing 'mission_id' field.\n";
                }
            }},
            {"rtl", [this](const nlohmann::json& cmd){ 
                std::cout << "GCSCommandHandler: Processing RTL command\n";
                bus.publish(RtlRequestEvent{});
            }},
            {"set_home", [this](const nlohmann::json& cmd){ 
                std::cout << "GCSCommandHandler: Processing set home command\n";
                bus.publish(SetHomeRequestEvent{});
            }}
        };
};