#pragma once

#include "../../../third_party/json.hpp"
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"
#include "../../mission/Waypoint.h"
#include "../../config/ConfigManager.h"
#include <unordered_map>
#include <functional>
#include <iostream>
#include <vector>
#include <string>
#include <limits>
#include <cmath>

class GCSMissionHandler {
    public:
        GCSMissionHandler(EventBus& bus, const MissionConfig& config)
            : bus(bus), config(config) {}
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
            // En son GERCEKTEN goreve yazilan hiz. Ayni hizi her waypoint'e
            // tekrar yazmamak icin tutuluyor - asagidaki nedene bak.
            float appliedSpeed = std::numeric_limits<float>::quiet_NaN();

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

                // WAYPOINT'LERDE YAVASLAMANIN SEBEBI BURASI.
                //
                // speed_m_s sonlu birakilan HER waypoint icin MAVSDK goreve ayri
                // bir MAV_CMD_DO_CHANGE_SPEED ogesi ekler. GCS ayni hizi (ornegin
                // 10 m/s) her waypoint'e yazdiginda gorev
                //     WP, SPEED, WP, SPEED, WP, SPEED, ...
                // seklinde diziliyor. PX4 konum ICERMEYEN bir gorev ogesini
                // isleyebilmek icin once icinde bulundugu ogeyi tamamlamis olmali;
                // aradaki her SPEED ogesinde ayar noktasi bir dongu boyunca
                // aracin bulundugu konuma sabitleniyor, yani arac her waypoint'te
                // bir an duruyor ve sonra tekrar hizlaniyor.
                //
                // Cozum: hizi yalnizca DEGISTIGINDE yaz. Boylece 15 waypoint'lik
                // gorevde 15 degil 1 tane DO_CHANGE_SPEED olusuyor; hiz ayni
                // kaldigi surece aradaki waypoint'ler saf NAV_WAYPOINT olarak
                // arka arkaya gelir ve PX4 duraksamadan gecer.
                //
                // Ayrica speed_m_s'in MAVSDK varsayilani NaN'dir ve "hizi
                // degistirme" demektir; buraya 0 yazmak sonlu bir deger oldugu
                // icin hedef hizi 0 m/s olan bir DO_CHANGE_SPEED urettiriyordu.
                if (speed > 0.0f && !(std::isfinite(appliedSpeed) &&
                                      std::fabs(speed - appliedSpeed) < 0.01f)) {
                    // Not: mavsdk::MissionRaw::MissionItem'da hiz alani yoktur,
                    // orada ayri bir DO_CHANGE_SPEED komutu gerekir.
                    item.speed_m_s = speed;
                    appliedSpeed = speed;
                }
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

                // KABUL YARICAPI - waypoint'te tasinabilen hizi DOGRUDAN belirler.
                //
                // PX4 cok rotorluda bir waypoint'ten gecis hizi
                //     v_max = sqrt(MPC_ACC_HOR * yaricap * tan(alpha / 2))
                // ile sinirli (alpha = bacaklar arasindaki ac). Alan bos
                // birakilirsa MAVSDK 3 m'ye sabitliyor; bu PX4'un kendi
                // NAV_ACC_RAD varsayilanindan (10 m) bile dar, yani arac
                // istenen hiz 20 m/s olsa bile waypoint'i tutturmak icin
                // yavasliyor. Varsayilan artik config'ten geliyor.
                //
                // GCS bu alani "acceptance_radius" adiyla gonderiyor; yalnizca
                // "acceptance_radius_m" aranirsa deger sessizce dusuyordu.
                if (wp.contains("acceptance_radius_m")) {
                    item.acceptance_radius_m =
                        floatOr(wp, "acceptance_radius_m", config.acceptance_radius_m);
                } else if (wp.contains("acceptance_radius")) {
                    item.acceptance_radius_m =
                        floatOr(wp, "acceptance_radius", config.acceptance_radius_m);
                } else {
                    item.acceptance_radius_m = config.acceptance_radius_m;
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

                // Fotograf waypoint'inde arac yavaslamamali: fly-through
                // OTOMATIK acilir. MAVSDK bunu NAV_WAYPOINT param1'i (bekleme
                // suresi) 0.5 s yerine 0 s ve kabul yaricapi 1 m yerine 3 m
                // olarak kodlar - yani arac waypoint'te durup tekrar hizlanmaz.
                if (item.camera_action == mavsdk::Mission::MissionItem::CameraAction::TakePhoto) {
                    if (!item.is_fly_through) {
                        std::cout << "GCSMissionHandler: Waypoint #" << wpIndex
                                  << " fotograf cekiyor, is_fly_through otomatik true yapildi.\n";
                        item.is_fly_through = true;
                    }
                    // loiter_time_s > 0 fly-through'un tam tersidir: MAVSDK araya
                    // bir NAV_DELAY ogesi koyar ve arac waypoint'te bekler.
                    if (std::isfinite(item.loiter_time_s) && item.loiter_time_s > 0.0f) {
                        std::cout << "GCSMissionHandler: Waypoint #" << wpIndex
                                  << " fotograf waypoint'i; fly-through ile celisen loiter_time_s ("
                                  << item.loiter_time_s << " s) yok sayildi.\n";
                        item.loiter_time_s = std::numeric_limits<float>::quiet_NaN();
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
        MissionConfig config;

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
