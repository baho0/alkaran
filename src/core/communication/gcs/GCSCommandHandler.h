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
            std::string type = commandJson["type"];
            std::cout << "GCSCommandHandler: Handling command: " << type << "\n";

            auto it = commands.find(type);
            if (it == commands.end()) {
                std::cerr << "GCSCommandHandler: Unknown command type: " << type << "\n";
                return;
            }
            it->second(commandJson);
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
                SetHomeRequestEvent ev;
                if (cmd.contains("lat") && cmd.contains("lon") && cmd.contains("alt")) {
                    ev.lat = cmd["lat"];
                    ev.lon = cmd["lon"];
                    ev.alt = cmd["alt"];
                    ev.use_current = false;
                } else {
                    ev.lat = 0; ev.lon = 0; ev.alt = 0;
                    ev.use_current = true;
                }
                bus.publish(ev);
            }},
            {"goto", [this](const nlohmann::json& cmd){ 
                if(cmd.contains("lat") && cmd.contains("lon") && cmd.contains("alt")){
                    double lat = cmd["lat"];
                    double lon = cmd["lon"];
                    double alt = cmd["alt"];
                    std::cout << "GCSCommandHandler: Processing goto command -> lat=" << lat
                              << " lon=" << lon << " alt=" << alt << "\n";
                    bus.publish(GoToRequestEvent{lat, lon, alt});
                } else {
                    std::cerr << "GCSCommandHandler: goto command missing lat/lon/alt fields.\n";
                }
            }},
            {"competition_start", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: Yarışma modu başlatılıyor!\n";
                bus.publish(CompetitionStartEvent{});
            }},
            {"competition_stop", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: Yarışma modu durduruluyor.\n";
                bus.publish(CompetitionStopEvent{});
            }}
        };
};