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
#include <cmath>
#include <limits>

class GCSRawMissionHandler {
    public:
        GCSRawMissionHandler(EventBus& bus) : bus(bus) {}
        ~GCSRawMissionHandler() = default;

        void handleMission(const nlohmann::json& missionJson) {
            std::cout << "GCSRawMissionHandler: Handling mission data\n";

            if (!missionJson.is_object() || !missionJson.contains("waypoints") ||
                !missionJson["waypoints"].is_array()) {
                std::cerr << "GCSRawMissionHandler: Mission JSON does not contain valid 'waypoints' array.\n";
                return;
            }

            std::vector<Waypoint> waypoints;
            waypoints.reserve(missionJson["waypoints"].size());

            uint16_t seq = 0;     // Sequence counter
            bool is_first = true; // Track first waypoint
            size_t index = 0;

            for (const auto& wp : missionJson["waypoints"]) {
                const size_t wpIndex = index++;

                if (!wp.is_object()) {
                    std::cerr << "GCSRawMissionHandler: Waypoint #" << wpIndex
                              << " is not an object, skipping.\n";
                    continue;
                }

                std::string command;
                if (!getString(wp, "command", command)) {
                    std::cerr << "GCSRawMissionHandler: Waypoint #" << wpIndex
                              << " missing or invalid 'command' field, skipping.\n";
                    continue;
                }

                mavsdk::MissionRaw::MissionItem item{};
                bool ok = false;

                try {
                    if (command == "MAV_CMD_NAV_TAKEOFF") {
                        ok = buildTakeoff(wp, wpIndex, item);
                    } else if (command == "MAV_CMD_NAV_WAYPOINT") {
                        ok = buildWaypoint(wp, wpIndex, item);
                    } else if (command == "MAV_CMD_DO_CHANGE_SPEED") {
                        ok = buildChangeSpeed(wp, wpIndex, item);
                    } else if (command == "MAV_CMD_NAV_LAND") {
                        ok = buildLand(wp, wpIndex, item);
                    } else if (command == "MAV_CMD_NAV_LOITER_TO_ALT") {
                        ok = buildLoiterToAlt(wp, wpIndex, item);
                    } else {
                        std::cerr << "GCSRawMissionHandler: Waypoint #" << wpIndex
                                  << " has unsupported command '" << command << "', skipping.\n";
                        continue;
                    }
                } catch (const nlohmann::json::exception& e) {
                    std::cerr << "GCSRawMissionHandler: JSON error on waypoint #" << wpIndex
                              << " (" << command << "): " << e.what() << ", skipping.\n";
                    continue;
                }

                if (!ok) {
                    continue; // Hatali waypoint atlanir; seq numarasi harcanmaz.
                }

                // seq/current sadece gecerli item uretildikten sonra atanir:
                // aksi halde atlanan bir waypoint sequence'te bosluk birakir ve
                // PX4 gorev yuklemesini reddeder.
                item.seq = seq++;
                item.current = (is_first && usesCurrentFlag(command)) ? 1 : 0;
                if (usesCurrentFlag(command)) {
                    is_first = false;
                }
                item.mission_type = MAV_MISSION_TYPE_MISSION;

                Waypoint rawWaypoint;
                rawWaypoint.type = MissionType::MAV_RAW_MISSION;
                rawWaypoint.rawMissionItem = item;
                rawWaypoint.take_photo = wantsPhoto(wp);
                waypoints.push_back(rawWaypoint);
            }

            std::cout << "GCSRawMissionHandler: Total waypoints processed: " << waypoints.size() << "\n";
            if (waypoints.empty()) {
                std::cerr << "GCSRawMissionHandler: No valid waypoints, mission not published.\n";
                return;
            }

            std::string mission_id = "default";
            getString(missionJson, "mission_id", mission_id);
            std::cout << "GCSRawMissionHandler: Publishing event for mission_id: " << mission_id << "\n";
            bus.publish(MissionReceivedEvent{waypoints, mission_id});
            std::cout << "GCSRawMissionHandler: Event published successfully\n";
        }

    private:
        EventBus& bus;

        // Bu waypoint'te Pi kamerasiyla fotograf cekilecek mi.
        // MissionRaw::MissionItem'in camera_action alani olmadigi icin isaret
        // JSON'dan okunup Waypoint uzerinde tasinir. Standart gorevlerle ayni
        // alan adi ("camera_action": "TAKE_PHOTO") desteklenir; kisa yol olarak
        // "take_photo": true de kabul edilir.
        static bool wantsPhoto(const nlohmann::json& wp) {
            std::string action;
            if (getString(wp, "camera_action", action) && action == "TAKE_PHOTO") {
                return true;
            }
            return boolOr(wp, "take_photo", false);
        }

        // Orijinal davranis: 'current' bayragi yalnizca ilk TAKEOFF/WAYPOINT
        // ogesine verilir, DO_CHANGE_SPEED / LAND / LOITER etkilemez.
        static bool usesCurrentFlag(const std::string& command) {
            return command == "MAV_CMD_NAV_TAKEOFF" || command == "MAV_CMD_NAV_WAYPOINT";
        }

        // ---- Tip guvenli JSON okuyucular -------------------------------------
        // nlohmann operator[]/value() eksik veya yanlis tipli alanlarda
        // json::type_error atar; bu yardimcilar bunun yerine false doner.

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

        static float floatOr(const nlohmann::json& j, const char* key, float fallback) {
            float value = 0.0f;
            return getFloat(j, key, value) ? value : fallback;
        }

        // MAVLink'te "bu alani kullanma" NaN ile ifade edilir. Ozellikle yaw
        // (param4) icin kritik: sonlu bir deger yazmak araca "bu waypoint'te su
        // yone don" demektir; 0.0 varsayilani her waypoint'te KUZEYE donmeyi
        // emreder ve arac donusu tamamlamak icin durur.
        static float floatOrNan(const nlohmann::json& j, const char* key) {
            return floatOr(j, key, std::numeric_limits<float>::quiet_NaN());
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

        // lat/lon 1e7 ile carpilip int32'ye cast ediliyor; aralik disi bir deger
        // tasma yapip aracin bambaska bir koordinata ucmasina yol acar.
        static bool readPosition(const nlohmann::json& wp, size_t wpIndex, const char* what,
                                 double& lat, double& lon) {
            if (!getDouble(wp, "lat", lat) || !getDouble(wp, "lon", lon)) {
                std::cerr << "GCSRawMissionHandler: " << what << " #" << wpIndex
                          << " missing or invalid 'lat'/'lon'.\n";
                return false;
            }
            if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
                std::cerr << "GCSRawMissionHandler: " << what << " #" << wpIndex
                          << " has out-of-range coordinates (lat=" << lat
                          << ", lon=" << lon << "), skipping.\n";
                return false;
            }
            return true;
        }

        static void setPosition(mavsdk::MissionRaw::MissionItem& item, double lat, double lon) {
            item.x = static_cast<int32_t>(lat * 1e7);
            item.y = static_cast<int32_t>(lon * 1e7);
        }

        // ---- Komut kuruculari -------------------------------------------------

        static bool buildTakeoff(const nlohmann::json& wp, size_t wpIndex,
                                 mavsdk::MissionRaw::MissionItem& item) {
            double lat = 0.0, lon = 0.0;
            float alt = 0.0f;
            if (!readPosition(wp, wpIndex, "Takeoff", lat, lon)) {
                return false;
            }
            if (!getFloat(wp, "alt", alt)) {
                std::cerr << "GCSRawMissionHandler: Takeoff #" << wpIndex
                          << " missing or invalid 'alt'.\n";
                return false;
            }

            item.command = MAV_CMD_NAV_TAKEOFF;
            item.frame = MAV_FRAME_GLOBAL_RELATIVE_ALT_INT;
            setPosition(item, lat, lon);
            item.z = alt;
            item.param1 = floatOr(wp, "min_pitch", 0.0f); // minimum pitch
            item.param4 = floatOrNan(wp, "yaw_deg");      // yaw angle, NaN = mevcut yon
            item.autocontinue = 1;
            return true;
        }

        static bool buildWaypoint(const nlohmann::json& wp, size_t wpIndex,
                                  mavsdk::MissionRaw::MissionItem& item) {
            double lat = 0.0, lon = 0.0;
            float alt = 0.0f;
            if (!readPosition(wp, wpIndex, "Waypoint", lat, lon)) {
                return false;
            }
            if (!getFloat(wp, "alt", alt)) {
                std::cerr << "GCSRawMissionHandler: Waypoint #" << wpIndex
                          << " missing or invalid 'alt'.\n";
                return false;
            }

            item.command = MAV_CMD_NAV_WAYPOINT;
            item.frame = MAV_FRAME_GLOBAL_RELATIVE_ALT_INT;
            setPosition(item, lat, lon);
            item.z = alt;

            // Fotograf waypoint'inde arac yavaslamamali: her kare ayni hizda,
            // ayni irtifada gecilsin diye fly-through OTOMATIK acilir.
            bool fly_through = boolOr(wp, "is_fly_through", true);
            if (wantsPhoto(wp) && !fly_through) {
                std::cout << "GCSRawMissionHandler: Waypoint #" << wpIndex
                          << " fotograf cekiyor, is_fly_through otomatik true yapildi.\n";
                fly_through = true;
            }

            // DIKKAT: fly-through NAV_WAYPOINT'in param1'idir (waypoint'te
            // bekleme suresi, 0 = hic durma). autocontinue ile ILGISI YOKTUR:
            // autocontinue = 0 aracin gorevi o ogede tamamen duraklatmasi
            // demektir, eskiden is_fly_through yanlislikla oraya yaziliyordu.
            item.param1 = fly_through ? 0.0f : floatOr(wp, "hold_time_s", 1.0f);
            // Kabul yaricapi (param2): GCS bir deger vermediyse 0 gonderilir ve
            // PX4 kendi NAV_ACC_RAD parametresini kullanir. Buraya sabit 5 m
            // yazmak, araca ayarlanmis yaricaptan daha DAR bir hedef dayatip
            // waypoint'i tam tutturmak icin yavaslamasina yol aciyordu.
            item.param2 = floatOr(wp, "acceptance_radius", 0.0f);
            // param3 = gecis yaricapi; 0 = waypoint'in tam icinden gec.
            item.param3 = floatOr(wp, "pass_radius", 0.0f);
            // yaw_deg gonderilmediyse NaN: arac mevcut yon modunu korur. Burada
            // 0.0 kullanmak her waypoint'te kuzeye donme emri demekti ve arac
            // donusu bitirmek icin waypoint'te yavasliyordu.
            item.param4 = floatOrNan(wp, "yaw_deg");
            item.autocontinue = 1;
            return true;
        }

        static bool buildChangeSpeed(const nlohmann::json& wp, size_t wpIndex,
                                     mavsdk::MissionRaw::MissionItem& item) {
            float speed = 0.0f;
            if (!getFloat(wp, "speed", speed)) {
                std::cerr << "GCSRawMissionHandler: Change speed #" << wpIndex
                          << " missing or invalid 'speed'.\n";
                return false;
            }
            std::cout << "GCSRawMissionHandler: Change speed command: " << speed << " m/s\n";

            item.command = MAV_CMD_DO_CHANGE_SPEED;
            item.frame = MAV_FRAME_MISSION;
            item.param1 = 0;         // Speed type: 0 = airspeed
            item.param2 = speed;     // Speed in m/s
            item.param3 = -1;        // Throttle percentage: -1 = no change
            item.param4 = 0;         // 0 = absolute speed, 1 = relative
            item.autocontinue = 1;   // DO commands must autocontinue
            item.x = 0;
            item.y = 0;
            item.z = 0;
            return true;
        }

        static bool buildLand(const nlohmann::json& wp, size_t wpIndex,
                              mavsdk::MissionRaw::MissionItem& item) {
            double lat = 0.0, lon = 0.0;
            if (!readPosition(wp, wpIndex, "Land", lat, lon)) {
                return false;
            }

            item.command = MAV_CMD_NAV_LAND;
            item.frame = MAV_FRAME_GLOBAL_RELATIVE_ALT_INT;
            setPosition(item, lat, lon);
            item.z = 0.0f;
            item.param4 = floatOrNan(wp, "yaw_deg"); // pist heading, NaN = serbest
            item.autocontinue = 1;
            return true;
        }

        static bool buildLoiterToAlt(const nlohmann::json& wp, size_t wpIndex,
                                     mavsdk::MissionRaw::MissionItem& item) {
            double lat = 0.0, lon = 0.0;
            float alt = 0.0f;
            if (!readPosition(wp, wpIndex, "Loiter to alt", lat, lon)) {
                return false;
            }
            if (!getFloat(wp, "alt", alt)) {
                std::cerr << "GCSRawMissionHandler: Loiter to alt #" << wpIndex
                          << " missing or invalid 'alt'.\n";
                return false;
            }

            item.command = MAV_CMD_NAV_LOITER_TO_ALT;
            item.frame = MAV_FRAME_GLOBAL_RELATIVE_ALT_INT;
            setPosition(item, lat, lon);
            item.z = alt;
            item.param1 = floatOr(wp, "heading_required", 0.0f); // 0=False, 1=True
            item.param2 = floatOr(wp, "loiter_radius", 30.0f);   // Loiter radius (m)
            item.param3 = 0.0f;                                  // Empty (not used)
            item.param4 = floatOr(wp, "exit_xtrack", 0.0f);      // 0=center, 1=exit location
            // NAV_LOITER_TO_ALT'ta fly-through kavrami param4 (exit_xtrack) ile
            // ifade edilir; autocontinue her zaman 1 olmali, aksi halde gorev
            // bu ogede duraklar.
            item.autocontinue = 1;
            return true;
        }
};
