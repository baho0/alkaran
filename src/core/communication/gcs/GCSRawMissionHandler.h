#pragma once
#include "../../../third_party/json.hpp"
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"
#include "../../mission/Waypoint.h"
#include <unordered_map>
#include <functional>
#include <iostream>
#include <vector>

class GCSRawMissionHandler {
    public:
        GCSRawMissionHandler(EventBus& bus) : bus(bus) {}
        ~GCSRawMissionHandler() = default;
    
        void handleMission(const nlohmann::json& missionJson) {
            std::cout << "GCSRawMissionHandler: Handling mission data\n";
            std::vector<Waypoint> waypoints;
            waypoints.reserve(20); // Pre-allocate space to avoid reallocation

            if (missionJson.contains("waypoints") && missionJson["waypoints"].is_array()) {
                uint16_t seq = 0; // Sequence counter
                bool is_first = true; // Track first waypoint
                for (const auto& wp : missionJson["waypoints"]) {
                    if(wp.contains("command") && wp["command"] == "MAV_CMD_NAV_TAKEOFF") {
                        mavsdk::MissionRaw::MissionItem item{};
                        item.seq = seq++;
                        item.current = is_first ? 1 : 0;
                        is_first = false;
                        item.command = MAV_CMD_NAV_TAKEOFF;
                        item.frame = MAV_FRAME_GLOBAL_RELATIVE_ALT_INT;
                        item.mission_type = MAV_MISSION_TYPE_MISSION;
                        
                        if(!wp.contains("lat") || !wp.contains("lon") || !wp.contains("alt")) {
                            std::cerr << "GCSRawMissionHandler: Takeoff missing required fields (lat, lon, alt).\n";
                            continue;
                        }
                        double lat = wp["lat"].get<double>();
                        double lon = wp["lon"].get<double>();
                        float alt = wp["alt"].get<float>();
                        item.x = static_cast<int32_t>(lat * 1e7);
                        item.y = static_cast<int32_t>(lon * 1e7);
                        item.z = alt;
                        
                        // param1: minimum pitch (default 0)
                        item.param1 = wp.value("min_pitch", 0.0f);
                        // param4: yaw angle
                        if(wp.contains("yaw_deg")){
                            item.param4 = wp.value("yaw_deg", 0.0f);
                        } else {
                            item.param4 = 0.0f;
                        }
                        item.autocontinue = 1;
                        
                        Waypoint rawWaypoint;
                        rawWaypoint.type = MissionType::MAV_RAW_MISSION;
                        rawWaypoint.rawMissionItem = item;
                        waypoints.push_back(rawWaypoint);

                    }else if(wp.contains("command") && wp["command"] == "MAV_CMD_NAV_WAYPOINT") {
                        mavsdk::MissionRaw::MissionItem item{};
                        item.seq = seq++;
                        item.current = is_first ? 1 : 0;
                        is_first = false;
                        item.command = MAV_CMD_NAV_WAYPOINT;
                        item.frame = MAV_FRAME_GLOBAL_RELATIVE_ALT_INT;
                        item.mission_type = MAV_MISSION_TYPE_MISSION;
                        
                        if(!wp.contains("lat") || !wp.contains("lon") || !wp.contains("alt")) {
                            std::cerr << "GCSRawMissionHandler: Waypoint missing required fields (lat, lon, alt).\n";
                            continue;
                        }
                        double lat = wp["lat"].get<double>();
                        double lon = wp["lon"].get<double>();
                        float alt = wp["alt"].get<float>();
                        item.x = static_cast<int32_t>(lat * 1e7);
                        item.y = static_cast<int32_t>(lon * 1e7);
                        item.z = alt;
                        // autocontinue HER ZAMAN 1 olmali; yoksa mission bu item'da durur.
                        // "is_fly_through" ile karistirilmamali (o param2/acceptance ile ilgili).
                        item.autocontinue = 1;
                        // param2: acceptance radius (m). Kucuk = WP'nin daha yakinindan gec.
                        if(wp.contains("acceptance_radius")){
                            item.param2 = wp.value("acceptance_radius", 5.0f);
                        } else {
                            item.param2 = 5.0f; // Default to 5.0 if not specified
                        }

                        if(wp.contains("yaw_deg")){
                            item.param4 = wp.value("yaw_deg", 0.0f);
                        } else {
                            item.param4 = 0.0f; // Default to 0.0 if not specified
                        }
                        

                        Waypoint rawWaypoint;
                        rawWaypoint.type = MissionType::MAV_RAW_MISSION;
                        rawWaypoint.rawMissionItem = item;
                        waypoints.push_back(rawWaypoint);

                    }else if(wp.contains("command") && wp["command"] == "MAV_CMD_DO_CHANGE_SPEED") {
                        mavsdk::MissionRaw::MissionItem item{};
                        std::cout << "GCSRawMissionHandler: Change speed command: " << "\n";
                        item.seq = seq++;
                        item.current = 0;
                        item.command = MAV_CMD_DO_CHANGE_SPEED;
                        item.frame = MAV_FRAME_MISSION;
                        item.mission_type = MAV_MISSION_TYPE_MISSION;
                        if(!wp.contains("speed")) {
                            std::cerr << "GCSRawMissionHandler: Change speed command missing required field (speed).\n";
                            continue;
                        }
                        item.param1 = 0; // Speed type: 0 = airspeed
                        item.param2 = wp["speed"].get<float>(); // Speed in m/s
                        item.param3 = -1; // Throttle percentage: -1 = no change
                        item.param4 = 0; // 0 = absolute speed, 1 = relative
                        item.autocontinue = 1; // DO commands must autocontinue
                        item.x = 0;
                        item.y = 0;
                        item.z = 0;

                        Waypoint rawWaypoint;
                        rawWaypoint.type = MissionType::MAV_RAW_MISSION;
                        rawWaypoint.rawMissionItem = item;
                        waypoints.push_back(rawWaypoint);
                    }else if(wp.contains("command") && wp["command"] == "MAV_CMD_DO_LAND_START") {
                        // PX4-guvenli: DO_LAND_START koordinatsiz, MAV_FRAME_MISSION.
                        // (QGC de firmware koordinat istemiyorsa boyle gonderir.)
                        // Koordinatli/RELATIVE_ALT frame PX4 tarafindan "Invalid
                        // item" ile reddediliyordu.
                        mavsdk::MissionRaw::MissionItem item{};
                        item.seq = seq++;
                        item.current = 0;
                        item.command = MAV_CMD_DO_LAND_START;
                        item.frame = MAV_FRAME_MISSION;
                        item.mission_type = MAV_MISSION_TYPE_MISSION;
                        item.autocontinue = 1;
                        item.param1 = 0; item.param2 = 0; item.param3 = 0; item.param4 = 0;
                        item.x = 0; item.y = 0; item.z = 0;
                        std::cout << "GCSRawMissionHandler: DO_LAND_START eklendi (MISSION frame).\n";

                        Waypoint rawWaypoint;
                        rawWaypoint.type = MissionType::MAV_RAW_MISSION;
                        rawWaypoint.rawMissionItem = item;
                        waypoints.push_back(rawWaypoint);
                    }else if (wp["command"] == "MAV_CMD_NAV_LAND") {
                        mavsdk::MissionRaw::MissionItem item{};
                        item.seq = seq++;
                        item.current = 0;
                        item.command = MAV_CMD_NAV_LAND;
                        item.frame   = MAV_FRAME_GLOBAL_RELATIVE_ALT_INT;
                        item.mission_type = MAV_MISSION_TYPE_MISSION;

                        double lat = wp["lat"].get<double>();
                        double lon = wp["lon"].get<double>();
                        item.x = static_cast<int32_t>(lat * 1e7);
                        item.y = static_cast<int32_t>(lon * 1e7);
                        item.z = 0.0f;

                        item.param4 = wp.value("yaw_deg", 0.0f); // pist heading
                        item.autocontinue = 1;

                        Waypoint rawWaypoint;
                        rawWaypoint.type = MissionType::MAV_RAW_MISSION;
                        rawWaypoint.rawMissionItem = item;
                        waypoints.push_back(rawWaypoint);
                        
                    }else if(wp["command"] == "MAV_CMD_NAV_LOITER_TO_ALT"){
                        mavsdk::MissionRaw::MissionItem item{};
                        item.seq = seq++;
                        item.current = 0;
                        item.command = MAV_CMD_NAV_LOITER_TO_ALT;
                        item.frame = MAV_FRAME_GLOBAL_RELATIVE_ALT_INT;
                        item.mission_type = MAV_MISSION_TYPE_MISSION;
                        
                        if(!wp.contains("lat") || !wp.contains("lon") || !wp.contains("alt")) {
                            std::cerr << "GCSRawMissionHandler: Loiter to alt waypoint missing required fields (lat, lon, alt).\n";
                            continue;
                        }
                        double lat = wp["lat"].get<double>();
                        double lon = wp["lon"].get<double>();
                        float alt = wp["alt"].get<float>();
                        item.x = static_cast<int32_t>(lat * 1e7);
                        item.y = static_cast<int32_t>(lon * 1e7);
                        item.z = alt;
                        
                        // param1: Heading Required (0=False, 1=True)
                        item.param1 = wp.value("heading_required", 0.0f);
                        
                        // param2: Loiter radius in meters
                        if(wp.contains("loiter_radius")){
                            item.param2 = wp.value("loiter_radius", 30.0f);
                        } else {
                            item.param2 = 30.0f; // Default 30m radius
                        }
                        
                        // param3: Empty (not used)
                        item.param3 = 0.0f;
                        
                        // param4: Exit xtrack location: 0 for center, 1 for exit location
                        item.param4 = wp.value("exit_xtrack", 0.0f);

                        // LOITER_TO_ALT hedef irtifaya inince BIR SONRAKI item'a
                        // (LAND) gecmeli -> autocontinue HER ZAMAN 1.
                        item.autocontinue = 1;

                        Waypoint rawWaypoint;
                        rawWaypoint.type = MissionType::MAV_RAW_MISSION;
                        rawWaypoint.rawMissionItem = item;
                        waypoints.push_back(rawWaypoint);
                    }else if(wp["command"] == "MAV_CMD_NAV_LOITER_UNLIMITED"){
                        // Görev bitince hover - land yok, sonsuz loiter
                        mavsdk::MissionRaw::MissionItem item{};
                        item.seq = seq++;
                        item.current = 0;
                        item.command = MAV_CMD_NAV_LOITER_UNLIM;
                        item.frame = MAV_FRAME_GLOBAL_RELATIVE_ALT_INT;
                        item.mission_type = MAV_MISSION_TYPE_MISSION;
                        item.autocontinue = 0; // sonsuz loiter, devam etme

                        if(!wp.contains("lat") || !wp.contains("lon") || !wp.contains("alt")) {
                            std::cerr << "GCSRawMissionHandler: Loiter unlimited waypoint missing required fields.\n";
                            continue;
                        }
                        double lat = wp["lat"].get<double>();
                        double lon = wp["lon"].get<double>();
                        float alt = wp["alt"].get<float>();
                        item.x = static_cast<int32_t>(lat * 1e7);
                        item.y = static_cast<int32_t>(lon * 1e7);
                        item.z = alt;

                        // param3: Loiter radius (pozitif = saat yönü, negatif = ters)
                        item.param3 = wp.value("loiter_radius", 60.0f);

                        std::cout << "GCSRawMissionHandler: LOITER_UNLIMITED eklendi - hover noktasi.\n";

                        Waypoint rawWaypoint;
                        rawWaypoint.type = MissionType::MAV_RAW_MISSION;
                        rawWaypoint.rawMissionItem = item;
                        waypoints.push_back(rawWaypoint);
                    }else if(wp.contains("command") && wp["command"] == "MAV_CMD_NAV_TAKEOFF"){

                    }
                    else {
                        std::cerr << "GCSRawMissionHandler: Waypoint missing 'command' field.\n";
                    }
                }
                std::cout << "GCSRawMissionHandler: Total waypoints processed: " << waypoints.size() << "\n";
                std::string mission_id = missionJson.value("mission_id", "default");
                std::cout << "GCSRawMissionHandler: Publishing event for mission_id: " << mission_id << "\n";
                bus.publish(MissionReceivedEvent{waypoints, mission_id});
                std::cout << "GCSRawMissionHandler: Event published successfully\n";
            } else {
                std::cerr << "GCSRawMissionHandler: Mission JSON does not contain valid 'waypoints' array.\n";
            }
        }
    private:
        EventBus& bus;
};