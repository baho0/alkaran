#pragma once

#include <string>
#include "../../third_party/json.hpp"
#include <fstream>
#include <iostream>

enum class VehicleType {
    QUADCOPTER,
    FIXED_WING,
    VTOL
};

class ConfigManager {
public:
    ConfigManager() = default;
    void loadConfig(const std::string& file_path) {
        config_file.open(file_path);
        if (!config_file.is_open()) {
            std::cerr << "ConfigManager: Could not open config file: " << file_path << ". Using default settings.\n";
            return;
        }

        nlohmann::json config_json;
        config_file >> config_json;

        if (config_json.contains("port")) {
            gcs_port = config_json["port"].get<int>();
        }

        if (config_json.contains("connection_url")) {
            default_connection_url = config_json["connection_url"].get<std::string>();
        }

        if (config_json.contains("vehicle_type")) {
            std::string type_str = config_json["vehicle_type"].get<std::string>();
            if (type_str == "QUADCOPTER") {
                vehicle_type = VehicleType::QUADCOPTER;
            } else if (type_str == "FIXED_WING") {
                vehicle_type = VehicleType::FIXED_WING;
            } else if (type_str == "VTOL") {
                vehicle_type = VehicleType::VTOL;
            }
        }

        // şartnameden kontrol et yine de
        if (config_json.contains("competition")) {
            auto& c = config_json["competition"];
            comp_server_host = c.value("server_host", comp_server_host);
            comp_server_port = c.value("server_port", comp_server_port);
            comp_team_number = c.value("team_number", comp_team_number);
            comp_username    = c.value("username", comp_username);
            comp_password    = c.value("password", comp_password);
            comp_telemetry_hz= c.value("telemetry_rate_hz", comp_telemetry_hz);
            comp_match_duration_s  = c.value("match_duration_s", comp_match_duration_s);
            comp_hss_safe_margin_m = c.value("hss_safe_margin_m", comp_hss_safe_margin_m);
        }
        if (config_json.contains("target_selection")) {
            auto& t = config_json["target_selection"];
            ts_max_distance     = t.value("max_distance_m", ts_max_distance);
            ts_navigate_timeout = t.value("navigate_timeout_s", ts_navigate_timeout);
            if (t.contains("weights")) {
                auto& w = t["weights"];
                w_dist    = w.value("distance",      w_dist);
                w_hdg     = w.value("heading_match",  w_hdg);
                w_cls     = w.value("closing_speed",  w_cls);
                w_slow    = w.value("rival_speed",    w_slow);
                w_hss     = w.value("hss_penalty",    w_hss);
                w_alt     = w.value("altitude",       w_alt);
            }
        }
    }
    int gcs_port = 1410;
    std::string default_connection_url = "udp://:14540";
    VehicleType vehicle_type = VehicleType::QUADCOPTER;

    std::string comp_server_host = "127.0.0.1";
    int    comp_server_port  = 5000;
    int    comp_team_number  = 0;
    std::string comp_username, comp_password;
    double comp_telemetry_hz = 2.0;
    double comp_match_duration_s  = 900.0;
    double comp_hss_safe_margin_m = 50.0;
    double ts_max_distance   = 200.0;
    double ts_navigate_timeout = 5.0;

    /// weightssss
    double w_dist = 0.50;
    double w_hdg  = 0.40;
    double w_cls  = 0.30;
    double w_slow = 0.20;
    double w_hss  = 0.60;
    double w_alt  = 0.15;

private:
    std::ifstream config_file;
};