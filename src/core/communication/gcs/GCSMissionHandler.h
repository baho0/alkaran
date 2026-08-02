#pragma once

#include "../../../third_party/json.hpp"
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"
#include "../../mission/Waypoint.h"
#include <unordered_map>
#include <functional>
#include <iostream>
#include <vector>
#include <string>
#include <limits>
#include <cmath>

class GCSMissionHandler {
    public:
        GCSMissionHandler(EventBus& bus) : bus(bus) {}
        ~GCSMissionHandler() = default;

        void handleMission(const nlohmann::json& missionJson) {
            std::cout << "GCSMissionHandler: Handling mission data\n";

            if (!missionJson.is_object() || !missionJson.contains("waypoints") ||
                !missionJson["waypoints"].is_array()) {
                std::cerr << "GCSMissionHandler: Mission JSON does not contain valid 'waypoints' array.\n";
                return;
            }

            std::vector<Waypoint> waypoints;
            waypoints.reserve(missionJson["waypoints"].size());
            size_t index = 0;

            for (const auto& wp : missionJson["waypoints"]) {
                const size_t wpIndex = index++;

                if (!wp.is_object()) {
                    std::cerr << "GCSMissionHandler: Waypoint #" << wpIndex
                              << " is not an object, skipping.\n";
                    continue;
                }

                double lat = 0.0;
                double lon = 0.0;
                float alt = 0.0f;

                // lat/lon eksikse sessizce 0,0'a (Gine Korfezi) ucmak yerine
                // waypoint atlanir.
                if (!getDouble(wp, "lat", lat) || !getDouble(wp, "lon", lon)) {
                    std::cerr << "GCSMissionHandler: Waypoint #" << wpIndex
                              << " missing or invalid 'lat'/'lon', skipping.\n";
                    continue;
                }
                if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
                    std::cerr << "GCSMissionHandler: Waypoint #" << wpIndex
                              << " has out-of-range coordinates (lat=" << lat
                              << ", lon=" << lon << "), skipping.\n";
                    continue;
                }
                if (!getFloat(wp, "alt", alt)) {
                    std::cerr << "GCSMissionHandler: Waypoint #" << wpIndex
                              << " missing or invalid 'alt', skipping.\n";
                    continue;
                }

                const float speed = floatOr(wp, "speed", 0.0f);
                std::cout << "Waypoint: lat=" << lat << ", lon=" << lon
                          << ", alt=" << alt << ", speed=" << speed << "\n";

                mavsdk::Mission::MissionItem item;
                item.latitude_deg = lat;
                item.longitude_deg = lon;
                item.relative_altitude_m = alt;
                item.speed_m_s = speed; // Note: mavsdk::MissionRaw::MissionItem does not have speed field directly you need to change by command
                item.is_fly_through = boolOr(wp, "is_fly_through", true);

                // Fixed-wing ve genel parametreler
                if (wp.contains("gimbal_pitch_deg")) {
                    item.gimbal_pitch_deg = floatOr(wp, "gimbal_pitch_deg", 0.0f);
                }

                if (wp.contains("gimbal_yaw_deg")) {
                    item.gimbal_yaw_deg = floatOr(wp, "gimbal_yaw_deg", 0.0f);
                }

                std::string camera_action_str;
                if (getString(wp, "camera_action", camera_action_str)) {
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
                    } else {
                        std::cerr << "GCSMissionHandler: Waypoint #" << wpIndex
                                  << " has unknown camera_action '" << camera_action_str
                                  << "', ignoring it.\n";
                    }
                }

                if (wp.contains("loiter_time_s")) {
                    item.loiter_time_s = floatOr(wp, "loiter_time_s", 0.0f);
                }

                if (wp.contains("acceptance_radius_m")) {
                    item.acceptance_radius_m =
                        floatOr(wp, "acceptance_radius_m", std::numeric_limits<float>::quiet_NaN());
                }

                if (wp.contains("yaw_deg")) {
                    item.yaw_deg = floatOr(wp, "yaw_deg", std::numeric_limits<float>::quiet_NaN());
                }

                if (wp.contains("camera_photo_interval_s")) {
                    item.camera_photo_interval_s = doubleOr(wp, "camera_photo_interval_s", 1.0);
                }

                // Vehicle action (TAKEOFF, LAND, TRANSITION_TO_FW, TRANSITION_TO_MC)
                std::string action_str;
                if (getString(wp, "vehicle_action", action_str)) {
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
                    } else {
                        std::cerr << "GCSMissionHandler: Waypoint #" << wpIndex
                                  << " has unknown vehicle_action '" << action_str
                                  << "', ignoring it.\n";
                    }
                }

                Waypoint waypoint;
                waypoint.type = MissionType::MAV_MISSION;
                waypoint.missionItem = item;
                // Pi kamerasi tetiklemesi gorev tipinden bagimsiz bu bayrakla
                // yapilir (raw gorevlerde camera_action alani yok).
                waypoint.take_photo =
                    (item.camera_action == mavsdk::Mission::MissionItem::CameraAction::TakePhoto);
                waypoints.push_back(waypoint);
            }

            if (waypoints.empty()) {
                std::cerr << "GCSMissionHandler: No valid waypoints, mission not published.\n";
                return;
            }

            std::string mission_id = "default_mission";
            getString(missionJson, "mission_id", mission_id);
            std::cout << "GCSMissionHandler: Publishing MissionReceivedEvent with mission_id: "
                      << mission_id << "\n";
            bus.publish(MissionReceivedEvent{waypoints, mission_id});
        }

    private:
        EventBus& bus;

        // ---- Tip guvenli JSON okuyucular -------------------------------------
        // nlohmann operator[]/value() yanlis tipli alanlarda json::type_error
        // atar; bu yardimcilar bunun yerine varsayilan degeri kullanir.

        static bool getString(const nlohmann::json& j, const char* key, std::string& out) {
            if (!j.contains(key) || !j[key].is_string()) {
                return false;
            }
            out = j[key].get<std::string>();
            return true;
        }

        static bool getDouble(const nlohmann::json& j, const char* key, double& out) {
            if (!j.contains(key) || !j[key].is_number()) {
                return false;
            }
            const double value = j[key].get<double>();
            if (!std::isfinite(value)) {
                return false;
            }
            out = value;
            return true;
        }

        static bool getFloat(const nlohmann::json& j, const char* key, float& out) {
            double value = 0.0;
            if (!getDouble(j, key, value)) {
                return false;
            }
            out = static_cast<float>(value);
            return true;
        }

        static double doubleOr(const nlohmann::json& j, const char* key, double fallback) {
            double value = 0.0;
            return getDouble(j, key, value) ? value : fallback;
        }

        static float floatOr(const nlohmann::json& j, const char* key, float fallback) {
            float value = 0.0f;
            return getFloat(j, key, value) ? value : fallback;
        }

        static bool boolOr(const nlohmann::json& j, const char* key, bool fallback) {
            if (!j.contains(key)) {
                return fallback;
            }
            if (j[key].is_boolean()) {
                return j[key].get<bool>();
            }
            if (j[key].is_number()) {
                return j[key].get<double>() != 0.0;
            }
            return fallback;
        }
};
