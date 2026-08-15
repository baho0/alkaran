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

// Raspberry Pi Camera Module 3 Wide (IMX708) ayarlari.
struct CameraConfig {
    bool enabled = true;
    std::string output_dir = "photos";

    // IMX708 tam cozunurluk. Varsayilan olarak tam kare cekilir.
    int width = 4608;
    int height = 2592;
    int quality = 93;

    // Camera Module 3'te PDAF otofokus var. Havadan cekimde otofokus hem
    // gecikme ekler hem de bosluga odaklanip kare kacirabilir; bu yuzden
    // varsayilan sonsuza sabit odak (lens_position 0 dioptri = sonsuz).
    std::string autofocus_mode = "manual"; // manual | auto | continuous
    float lens_position = 0.0f;

    // true: onizleme de tam cozunurlukte calisir, cekimde sensor mod degisimi
    // olmaz (en dusuk gecikme) ama ISP surekli 11.9MP isler - daha fazla
    // CPU/isi. false: onizleme dusuk cozunurluk, cekimde ~0.3-0.6s mod degisimi.
    bool full_res_preview = false;

    int capture_timeout_ms = 8000; // cekim sonrasi dosyayi bekleme suresi
    int startup_timeout_ms = 6000; // kamera surecinin isinma suresi

    // Bos birakilirsa rpicam-still, yoksa libcamera-still otomatik secilir.
    std::string binary;

    // rpicam-still'e aynen eklenecek ekstra argumanlar (bosluklarla ayrilmis).
    std::string extra_args;
};

// Cekilen fotograflarin ham JPEG olarak akitildigi TCP sunucusu.
struct PhotoStreamConfig {
    bool enabled = true;
    int port = 14002;

    // Veri cekmeyen bir istemci gonderim dongusunu sonsuza dek kilitlemesin.
    int send_timeout_ms = 15000;

    int max_clients = 4;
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

        if (config_json.contains("camera") && config_json["camera"].is_object()) {
            loadCameraConfig(config_json["camera"]);
        }

        if (config_json.contains("photo_stream") && config_json["photo_stream"].is_object()) {
            loadPhotoStreamConfig(config_json["photo_stream"]);
        }

        if (photo_stream.enabled && photo_stream.port == gcs_port) {
            std::cerr << "ConfigManager: photo_stream.port (" << photo_stream.port
                      << ") is the same as the GCS port; photo streaming disabled.\n";
            photo_stream.enabled = false;
        }
    }
    int gcs_port = 1410;
    std::string default_connection_url = "udp://:14540";
    VehicleType vehicle_type = VehicleType::QUADCOPTER;
    CameraConfig camera;
    PhotoStreamConfig photo_stream;

private:
    void loadPhotoStreamConfig(const nlohmann::json& j) {
        readBool(j, "enabled", photo_stream.enabled);
        readInt(j, "port", photo_stream.port, 1, 65535);
        readInt(j, "send_timeout_ms", photo_stream.send_timeout_ms, 1000, 120000);
        readInt(j, "max_clients", photo_stream.max_clients, 1, 32);
    }

    void loadCameraConfig(const nlohmann::json& j) {
        readBool(j, "enabled", camera.enabled);
        readString(j, "output_dir", camera.output_dir);
        readInt(j, "width", camera.width, 64, 20000);
        readInt(j, "height", camera.height, 64, 20000);
        readInt(j, "quality", camera.quality, 1, 100);
        readString(j, "autofocus_mode", camera.autofocus_mode);
        readFloat(j, "lens_position", camera.lens_position);
        readBool(j, "full_res_preview", camera.full_res_preview);
        readInt(j, "capture_timeout_ms", camera.capture_timeout_ms, 500, 120000);
        readInt(j, "startup_timeout_ms", camera.startup_timeout_ms, 500, 120000);
        readString(j, "binary", camera.binary);
        readString(j, "extra_args", camera.extra_args);

        if (camera.autofocus_mode != "manual" && camera.autofocus_mode != "auto" &&
            camera.autofocus_mode != "continuous") {
            std::cerr << "ConfigManager: Unknown camera.autofocus_mode '" << camera.autofocus_mode
                      << "', falling back to 'manual'.\n";
            camera.autofocus_mode = "manual";
        }
    }

    static void readBool(const nlohmann::json& j, const char* key, bool& out) {
        if (j.contains(key) && j[key].is_boolean()) {
            out = j[key].get<bool>();
        }
    }

    static void readString(const nlohmann::json& j, const char* key, std::string& out) {
        if (j.contains(key) && j[key].is_string()) {
            out = j[key].get<std::string>();
        }
    }

    static void readInt(const nlohmann::json& j, const char* key, int& out, int min, int max) {
        if (!j.contains(key) || !j[key].is_number_integer()) {
            return;
        }
        const int value = j[key].get<int>();
        if (value < min || value > max) {
            std::cerr << "ConfigManager: camera." << key << " out of range (" << value
                      << "), keeping " << out << ".\n";
            return;
        }
        out = value;
    }

    static void readFloat(const nlohmann::json& j, const char* key, float& out) {
        if (j.contains(key) && j[key].is_number()) {
            out = j[key].get<float>();
        }
    }
};