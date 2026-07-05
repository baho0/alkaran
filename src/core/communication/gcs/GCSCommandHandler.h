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
            {"set_mode", [this](const nlohmann::json& cmd){
                if(!cmd.contains("mode")){
                    std::cerr << "GCSCommandHandler: set_mode 'mode' alani yok.\n";
                    return;
                }
                std::string mode = cmd["mode"];
                std::cout << "GCSCommandHandler: set_mode -> " << mode << "\n";
                if (mode == "HOLD" || mode == "LOITER") {
                    bus.publish(HoldRequestEvent{});
                } else if (mode == "LAND") {
                    bus.publish(LandRequestEvent{});
                } else if (mode == "RTL" || mode == "RETURN") {
                    bus.publish(RtlRequestEvent{});
                } else {
                    // STABILIZED, MANUAL gibi RC/manuel modlarin GCS'ten
                    // MAVSDK Action karsiligi yok; sessizce yoksay.
                    std::cerr << "GCSCommandHandler: desteklenmeyen/yoksayilan mode: "
                              << mode << "\n";
                }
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
            {"jump_to_wp", [this](const nlohmann::json& cmd){
                int idx = -1;
                if (cmd.contains("wp_index"))   idx = cmd["wp_index"];
                else if (cmd.contains("index")) idx = cmd["index"];
                if (idx >= 0) {
                    std::string mid = cmd.value("mission_id", "");
                    std::cout << "GCSCommandHandler: jump_to_wp -> mid='" << mid
                              << "' idx=" << idx << "\n";
                    bus.publish(JumpToMissionItemEvent{mid, idx});
                } else {
                    std::cerr << "GCSCommandHandler: jump_to_wp index/wp_index alani yok.\n";
                }
            }},
            {"goto_and_continue", [this](const nlohmann::json& cmd){
                int idx = -1;
                if (cmd.contains("wp_index"))   idx = cmd["wp_index"];
                else if (cmd.contains("index")) idx = cmd["index"];
                if (idx >= 0) {
                    std::string mid = cmd.value("mission_id", "");
                    double lat = cmd.value("lat", 0.0);
                    double lon = cmd.value("lon", 0.0);
                    double alt = cmd.value("alt", 0.0);
                    std::cout << "GCSCommandHandler: goto_and_continue -> idx=" << idx
                              << " mid='" << mid << "'"
                              << " (target: " << lat << "," << lon << " alt=" << alt << ")\n";
                    JumpToMissionItemEvent ev;
                    ev.mission_id = mid;
                    ev.item_index = idx;
                    ev.lat = lat;
                    ev.lon = lon;
                    bus.publish(ev);
                } else {
                    std::cerr << "GCSCommandHandler: goto_and_continue eksik alan.\n";
                }
            }},
            {"competition_start", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: Yarisma modu baslatiliyor!\n";
                bus.publish(CompetitionStartEvent{});
            }},
            {"competition_stop", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: Yarisma modu durduruluyor.\n";
                bus.publish(CompetitionStopEvent{});
            }},

            // ─── KAMIKAZE — sartname §6.2 ───────────────────────────
            // Mod degistirme: kullanici GCS'den hangi gorevin aktif olacagini
            // secer. Default AIR_COMBAT (hava-hava). KAMIKAZE iken
            // CompetitionLoop hava-hava hedef secimini durdurur, sadece
            // KamikazeMission state machine'i ucagi yer hedefine yonetir.
            // HSS kacinmasi her iki modda da aktif kalir.
            {"mission_mode_air_combat", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: Mod -> AIR_COMBAT\n";
                bus.publish(MissionModeChangeEvent{MissionMode::AIR_COMBAT});
            }},
            {"mission_mode_kamikaze", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: Mod -> KAMIKAZE\n";
                bus.publish(MissionModeChangeEvent{MissionMode::KAMIKAZE});
            }},

            // Kamikaze dalisini elle tetikle (mode KAMIKAZE olmali). Bu
            // event KamikazeMission tarafindan dinleniyor; mode
            // AIR_COMBAT ise yine de event cikar ama KamikazeMission
            // ic kontrolu sayesinde anlamsiz olmaz (qr_known_ false ise
            // gecersiz sayar). Daha guvenli: alkaran tarafinda mode
            // kontrolu yapilabilir, simdilik UI'da disable ediyoruz.
            {"kamikaze_start", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: KAMIKAZE START tetiklendi\n";
                bus.publish(KamikazeStartEvent{});
            }},
            {"kamikaze_abort", [this](const nlohmann::json& cmd){
                std::cout << "GCSCommandHandler: KAMIKAZE ABORT tetiklendi\n";
                bus.publish(KamikazeAbortEvent{});
            }}
        };
};