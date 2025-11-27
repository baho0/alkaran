#pragma once

#include "../../../third_party/json.hpp"
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"
#include "../../mission/Waypoint.h"
#include <unordered_map>
#include <functional>
#include <iostream>
#include <vector>

class GCSMissionHandler {
    public:
        GCSMissionHandler(EventBus& bus) : bus(bus) {}
        ~GCSMissionHandler() = default;

        void handleMission(const nlohmann::json& missionJson) {
            std::cout << "GCSMissionHandler: Handling mission data\n";
            std::vector<Waypoint> waypoints;
            if (missionJson.contains("waypoints") && missionJson["waypoints"].is_array()) {
                for (const auto& wp : missionJson["waypoints"]) {
                    double lat = wp.value("lat", 0.0);
                    double lon = wp.value("lon", 0.0);
                    float alt = wp.value("alt", 0.0);
                    float speed = wp.value("speed", 0.0f);
                    std::cout << "Waypoint: lat=" << lat << ", lon=" << lon << ", alt=" << alt << ", speed=" << speed << "\n";
                    
                    mavsdk::Mission::MissionItem item;
                    item.latitude_deg = lat;
                    item.longitude_deg = lon;
                    item.relative_altitude_m = alt;
                    item.speed_m_s = speed;
                    item.is_fly_through = true;
                    waypoints.push_back(Waypoint{
                        item
                    });
                }

                std::string mission_id = "default_mission";
                if(missionJson.contains("mission_id")) {
                    mission_id = missionJson["mission_id"];
                }
                std::cout << "GCSMissionHandler: Publishing MissionReceivedEvent with mission_id: " << mission_id << "\n";
                bus.publish<MissionReceivedEvent>({waypoints, mission_id});
            }
        }
    private:
        EventBus& bus;
};