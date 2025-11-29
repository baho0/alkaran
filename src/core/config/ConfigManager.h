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
    }
    int gcs_port = 1410;
    std::string default_connection_url = "udp://:14540";
    VehicleType vehicle_type = VehicleType::QUADCOPTER;

private:
    std::ifstream config_file;
};