#pragma once

#include "../../../third_party/json.hpp"
#include "../../eventbus/EventBus.h"
#include "../../eventbus/Events.h"
#include <unordered_map>
#include <functional>
#include <cctype>
#include <iostream>
#include <string>

class GCSCommandHandler {
    public:
        GCSCommandHandler(EventBus& bus) : bus(bus) {}
        ~GCSCommandHandler() = default;

        void handleCommand(const nlohmann::json& commandJson) {
            if (!commandJson.is_object()) {
                std::cerr << "GCSCommandHandler: Command is not a JSON object, ignoring.\n";
                return;
            }
            if (!commandJson.contains("type")) {
                std::cerr << "GCSCommandHandler: Command JSON does not contain 'type' field.\n";
                return;
            }
            if (!commandJson["type"].is_string()) {
                std::cerr << "GCSCommandHandler: Command 'type' must be a string, got: "
                          << commandJson["type"].dump() << "\n";
                return;
            }

            const std::string type = commandJson["type"].get<std::string>();
            std::cout << "GCSCommandHandler: Handling command: " << type << "\n";

            // find() kullaniyoruz: operator[] bilinmeyen anahtar icin bos bir
            // std::function olusturur ve cagirinca std::bad_function_call atar.
            auto it = commands.find(type);
            if (it == commands.end()) {
                std::cerr << "GCSCommandHandler: Unknown command type '" << type
                          << "', ignoring. Supported: " << supportedCommands() << "\n";
                return;
            }
            if (!it->second) {
                std::cerr << "GCSCommandHandler: Command '" << type
                          << "' has no handler bound, ignoring.\n";
                return;
            }

            try {
                it->second(commandJson);
            } catch (const nlohmann::json::exception& e) {
                std::cerr << "GCSCommandHandler: JSON error while handling '" << type
                          << "': " << e.what() << "\n";
            } catch (const std::exception& e) {
                std::cerr << "GCSCommandHandler: Error while handling '" << type
                          << "': " << e.what() << "\n";
            }
        }
    private:
        EventBus& bus;

        std::string supportedCommands() const {
            std::string list;
            for (const auto& entry : commands) {
                if (!list.empty()) {
                    list += ", ";
                }
                list += entry.first;
            }
            return list;
        }

        // Sayisal alanlari tip kontrolu ile okur; string/null/eksik alanlarda
        // json::type_error atmak yerine false doner.
        static bool readNumber(const nlohmann::json& cmd, const char* key, double& out) {
            if (!cmd.contains(key) || !cmd[key].is_number()) {
                return false;
            }
            out = cmd[key].get<double>();
            return true;
        }

        // Mod adi buyuk/kucuk harf duyarsiz karsilastirilir; GCS "hold" da
        // gonderebiliyor, "HOLD" da.
        static std::string toUpper(const std::string& text) {
            std::string out = text;
            for (char& c : out) {
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
            return out;
        }

        static bool readString(const nlohmann::json& cmd, const char* key, std::string& out) {
            if (!cmd.contains(key) || !cmd[key].is_string()) {
                return false;
            }
            out = cmd[key].get<std::string>();
            return true;
        }

        std::unordered_map<std::string, std::function<void(const nlohmann::json&)>> commands{
            {"takeoff", [this](const nlohmann::json& cmd){
                double altitude = 0.0;
                if (readNumber(cmd, "altitude", altitude)) {
                    std::cout << "GCSCommandHandler: Processing takeoff command with altitude " << altitude << "\n";
                    bus.publish(TakeoffRequestEvent{altitude});
                } else {
                    std::cerr << "GCSCommandHandler: Takeoff command missing or invalid 'altitude' field (must be a number).\n";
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
                std::string mission_id;
                if (readString(cmd, "mission_id", mission_id)) {
                    std::cout << "GCSCommandHandler: Processing mission upload command for mission_id " << mission_id << "\n";
                    bus.publish(MissionUploadRequestEvent{mission_id});
                } else {
                    std::cerr << "GCSCommandHandler: Mission upload command missing or invalid 'mission_id' field (must be a string).\n";
                }
            }},
            {"mission_start", [this](const nlohmann::json& cmd){
                std::string mission_id;
                if (readString(cmd, "mission_id", mission_id)) {
                    std::cout << "GCSCommandHandler: Processing mission start command for mission_id " << mission_id << "\n";
                    bus.publish(MissionStartRequestEvent{mission_id});
                } else {
                    std::cerr << "GCSCommandHandler: Mission start command missing or invalid 'mission_id' field (must be a string).\n";
                }
            }},
            {"rtl", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: Processing RTL command\n";
                bus.publish(RtlRequestEvent{});
            }},
            {"hold", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: Processing hold command\n";
                bus.publish(HoldRequestEvent{});
            }},
            {"set_mode", [this](const nlohmann::json& cmd){
                std::string mode;
                if (!readString(cmd, "mode", mode)) {
                    std::cerr << "GCSCommandHandler: set_mode command missing or invalid 'mode' field (must be a string).\n";
                    return;
                }
                const std::string normalized = toUpper(mode);
                std::cout << "GCSCommandHandler: Processing set_mode command: " << normalized << "\n";

                // Mod adlari ucus yazilimina gore degisir (PX4 "Hold",
                // ArduPilot "Loiter"), bu yuzden esanlamlilar da kabul edilir.
                if (normalized == "HOLD" || normalized == "LOITER" || normalized == "PAUSE") {
                    bus.publish(HoldRequestEvent{});
                } else if (normalized == "RTL" || normalized == "RETURN" ||
                           normalized == "RETURN_TO_LAUNCH") {
                    bus.publish(RtlRequestEvent{});
                } else if (normalized == "LAND") {
                    bus.publish(LandRequestEvent{});
                } else {
                    std::cerr << "GCSCommandHandler: Unknown mode '" << mode
                              << "', ignoring. Supported: HOLD, RTL, LAND\n";
                }
            }},
            {"set_home", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: Processing set home command\n";
                bus.publish(SetHomeRequestEvent{});
            }},
            {"goto", [this](const nlohmann::json& cmd){
                double lat = 0.0, lon = 0.0, alt = 0.0;
                if (!readNumber(cmd, "lat", lat) || !readNumber(cmd, "lon", lon)) {
                    std::cerr << "GCSCommandHandler: Goto command missing or invalid 'lat'/'lon'.\n";
                    return;
                }
                if (!readNumber(cmd, "alt", alt)) {
                    std::cerr << "GCSCommandHandler: Goto command missing or invalid 'alt'.\n";
                    return;
                }
                if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
                    std::cerr << "GCSCommandHandler: Goto command has out-of-range coordinates (lat="
                              << lat << ", lon=" << lon << "), ignoring.\n";
                    return;
                }

                GotoRequestEvent request;
                request.latitude = lat;
                request.longitude = lon;
                request.altitude = alt;

                // Irtifa varsayilan olarak GORELI yorumlanir - gorev formatiyla
                // ayni. Mutlak (AMSL) irtifa gondermek icin alt_type acikca
                // "absolute" yapilmali; yanlis yorum araci yere surer.
                std::string alt_type;
                if (readString(cmd, "alt_type", alt_type)) {
                    if (alt_type == "absolute" || alt_type == "amsl") {
                        request.altitude_is_relative = false;
                    } else if (alt_type != "relative") {
                        std::cerr << "GCSCommandHandler: Unknown alt_type '" << alt_type
                                  << "', using 'relative'.\n";
                    }
                }

                double yaw = 0.0;
                if (readNumber(cmd, "yaw", yaw)) {
                    request.yaw_deg = static_cast<float>(yaw);
                    request.has_yaw = true;
                }

                std::cout << "GCSCommandHandler: Processing goto command to " << lat << ", " << lon
                          << " at " << alt << " m ("
                          << (request.altitude_is_relative ? "relative" : "AMSL") << ")\n";
                bus.publish(request);
            }},
            {"drop", [this](const nlohmann::json& cmd){
                double drop_id = 0.0;
                if (!readNumber(cmd, "drop_id", drop_id)) {
                    std::cerr << "GCSCommandHandler: Drop command missing or invalid 'drop_id' field (must be a number).\n";
                    return;
                }

                DropRequestEvent request;
                request.drop_id = static_cast<int>(drop_id);

                std::cout << "GCSCommandHandler: Processing drop command for drop_id "
                          << request.drop_id << "\n";
                bus.publish(request);
            }},
            {"take_photo", [this](const nlohmann::json& cmd){
                // Gorev disinda, yerde kamera testi icin manuel tetikleme.
                std::string mission_id;
                readString(cmd, "mission_id", mission_id);
                std::cout << "GCSCommandHandler: Processing take photo command\n";
                bus.publish(PhotoCaptureRequestEvent{-1, mission_id});
            }}
        };
};
