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
                    item.speed_m_s = speed; // Note: mavsdk::MissionRaw::MissionItem does not have speed field directly you need to change by command
                    if(wp.contains("is_fly_through")){
                        item.is_fly_through = wp.value("is_fly_through", true);
                    } else {
                        item.is_fly_through = true; // Default to true if not specified
                    }
                    
                    // Fixed-wing ve genel parametreler
                    if (wp.contains("gimbal_pitch_deg")) {
                        item.gimbal_pitch_deg = wp.value("gimbal_pitch_deg", 0.0f);
                    }
                    
                    if (wp.contains("gimbal_yaw_deg")) {
                        item.gimbal_yaw_deg = wp.value("gimbal_yaw_deg", 0.0f);
                    }
                    
                    if (wp.contains("camera_action")) {
                        std::string camera_action_str = wp["camera_action"];
                        if (camera_action_str == "NONE") {
                            item.camera_action = mavsdk::Mission::MissionItem::CameraAction::None;
                        } else if (camera_action_str == "TAKE_PHOTO") {
                            item.camera_action = mavsdk::Mission::MissionItem::CameraAction::TakePhoto;
                        } else if (camera_action_str == "START_PHOTO_INTERVAL") {
                            item.camera_action = mavsdk::Mission::MissionItem::CameraAction::StartPhotoInterval;
                        } else if (camera_action_str == "STOP_PHOTO_INTERVAL") {
                            item.camera_action = mavsdk::Mission::MissionItem::CameraAction::StopPhotoInterval;
                        } else if (camera_action_str == "START_VIDEO") {
                            item.camera_action = mavsdk::Mission::MissionItem::CameraAction::StartVideo;
                        } else if (camera_action_str == "STOP_VIDEO") {
                            item.camera_action = mavsdk::Mission::MissionItem::CameraAction::StopVideo;
                        }
                    }
                    
                    if (wp.contains("loiter_time_s")) {
                        item.loiter_time_s = wp.value("loiter_time_s", 0.0f);
                    }
                    
                    if (wp.contains("acceptance_radius_m")) {
                        item.acceptance_radius_m = wp.value("acceptance_radius_m", std::numeric_limits<float>::quiet_NaN());
                    }
                    
                    if (wp.contains("yaw_deg")) {
                        item.yaw_deg = wp.value("yaw_deg", std::numeric_limits<float>::quiet_NaN());
                    }
                    
                    if (wp.contains("camera_photo_interval_s")) {
                        item.camera_photo_interval_s = wp.value("camera_photo_interval_s", 1.0);
                    }
                    
                    // Vehicle action (TAKEOFF, LAND, TRANSITION_TO_FW, TRANSITION_TO_MC)
                    if (wp.contains("vehicle_action")) {
                        std::string action_str = wp["vehicle_action"];
                        if (action_str == "TAKEOFF") {
                            item.vehicle_action = mavsdk::Mission::MissionItem::VehicleAction::Takeoff;
                        } else if (action_str == "LAND") {
                            item.vehicle_action = mavsdk::Mission::MissionItem::VehicleAction::Land;
                        } else if (action_str == "TRANSITION_TO_FW") {
                            item.vehicle_action = mavsdk::Mission::MissionItem::VehicleAction::TransitionToFw;
                        } else if (action_str == "TRANSITION_TO_MC") {
                            item.vehicle_action = mavsdk::Mission::MissionItem::VehicleAction::TransitionToMc;
                        } else if (action_str == "NONE") {
                            item.vehicle_action = mavsdk::Mission::MissionItem::VehicleAction::None;
                        }
                    }

                    Waypoint waypoint;
                    waypoint.type = MissionType::MAV_MISSION;
                    waypoint.missionItem = item;
                    waypoints.push_back(waypoint);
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