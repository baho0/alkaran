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
    // Bozuk/eksik config uygulamayi cokertmemeli: her hatada varsayilanlarla
    // devam edilir.
    void loadConfig(const std::string& file_path) {
        std::ifstream config_file(file_path);
        if (!config_file.is_open()) {
            std::cerr << "ConfigManager: Could not open config file: " << file_path << ". Using default settings.\n";
            return;
        }

        nlohmann::json config_json;
        try {
            config_file >> config_json;
        } catch (const std::exception& e) {
            std::cerr << "ConfigManager: Failed to parse " << file_path << ": " << e.what()
                      << ". Using default settings.\n";
            return;
        }

        if (!config_json.is_object()) {
            std::cerr << "ConfigManager: " << file_path
                      << " is not a JSON object. Using default settings.\n";
            return;
        }

        if (config_json.contains("port") && config_json["port"].is_number_integer()) {
            const int port = config_json["port"].get<int>();
            if (port > 0 && port <= 65535) {
                gcs_port = port;
            } else {
                std::cerr << "ConfigManager: 'port' out of range (" << port << "), keeping "
                          << gcs_port << ".\n";
            }
        }

        if (config_json.contains("connection_url") && config_json["connection_url"].is_string()) {
            default_connection_url = config_json["connection_url"].get<std::string>();
        }

        if (config_json.contains("vehicle_type") && config_json["vehicle_type"].is_string()) {
            std::string type_str = config_json["vehicle_type"].get<std::string>();
            if (type_str == "QUADCOPTER") {
                vehicle_type = VehicleType::QUADCOPTER;
            } else if (type_str == "FIXED_WING") {
                vehicle_type = VehicleType::FIXED_WING;
            } else if (type_str == "VTOL") {
                vehicle_type = VehicleType::VTOL;
            } else {
                std::cerr << "ConfigManager: Unknown vehicle_type '" << type_str
                          << "', keeping default.\n";
            }
        }
    }
    int gcs_port = 1410;
    std::string default_connection_url = "udp://:14540";
    VehicleType vehicle_type = VehicleType::QUADCOPTER;
};