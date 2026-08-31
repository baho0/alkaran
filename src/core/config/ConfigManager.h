#pragma once

#include <string>
#include <vector>
#include "../../third_party/json.hpp"
#include <fstream>
#include <iostream>

enum class VehicleType {
    QUADCOPTER,
    FIXED_WING,
    VTOL
};

// Hangi kamera donanimi kullanilacak.
//   CSI - Raspberry Pi seridi kamera (rpicam-still/libcamera-still ile).
//   USB - UVC uyumlu USB kamera (dogrudan V4L2 ile).
// Ikisi de ayni fotograf akisini besler ve ikisinde de cekilen fotografa GPS
// EXIF gomulur; fark yalnizca karenin nereden geldigidir.
enum class CameraType {
    CSI,
    USB
};

// UVC uyumlu USB kamera ayarlari (yalnizca camera.type == "usb" iken kullanilir).
struct UsbCameraConfig {
    // Bos birakilirsa /dev/video* taranir ve USB veriyoluna bagli ilk
    // goruntu yakalama cihazi secilir. Pi'de seritli kamera da bir
    // /dev/video* dugumu olusturdugu icin USB olanlar oncelenir.
    std::string device;

    // USB kameralar CSI sensoru kadar buyuk kare vermez; bu yuzden cozunurluk
    // camera.width/height'tan AYRIDIR. Surucu desteklemiyorsa en yakin
    // cozunurluge kirpilir ve gercek deger loglanir.
    int width = 1920;
    int height = 1080;

    // auto | MJPG | YUYV
    // auto: once MJPG denenir (kamera JPEG'i kendi uretir - CPU'ya en ucuzu),
    // olmazsa YUYV'ye dusulur ve kare libjpeg ile sikistirilir.
    std::string format = "auto";

    int fps = 30;

    // Surucudan istenen kare tamponu sayisi. Az olursa yakalama dongusu kare
    // kacirir, cok olursa cekim aninda elde daha eski bir kare kalabilir.
    int buffer_count = 4;

    // Cihaz acildiktan sonra pozlama/beyaz dengesinin oturmasi icin beklenen
    // sure. UVC kameralarda 3A kamera icinde calisir; akis basladiktan sonraki
    // ilk kareler karanlik/yesil gelebilir.
    int warmup_ms = 1500;
};

// Kamera ayarlari. Olculer/otofokus alanlari CSI (IMX708) icindir; USB kamera
// kendi alt bolumunu kullanir.
struct CameraConfig {
    bool enabled = true;

    // "csi" ya da "usb".
    CameraType type = CameraType::CSI;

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

    UsbCameraConfig usb;
};

// Cekilen fotograflarin ham JPEG olarak akitildigi TCP sunucusu.
struct PhotoStreamConfig {
    bool enabled = true;
    int port = 14002;

    // Veri cekmeyen bir istemci gonderim dongusunu sonsuza dek kilitlemesin.
    int send_timeout_ms = 15000;

    int max_clients = 4;
};

// Tek bir yuk birakma servosu.
//
// Darbe genislikleri gpiozero'daki AngularServo varsayilanlariyla ayni:
// 1000 us = min aci (kapali), 2000 us = max aci (acik). Python tarafinda
// dogrulanmis degerler oldugu icin ayni mekanik uclara denk gelir.
struct ServoConfig {
    int drop_id = 0;
    int gpio = 0; // BCM numarasi

    int closed_pulse_us = 1000; // yuk tutuluyor
    int open_pulse_us = 2000;   // yuk birakildi

    // Gozun acik kalacagi sure. Bu surenin sonunda servo kendiliginden kapali
    // konuma doner, yani tek bir "drop" komutu tam bir ac-kapa dizisidir.
    int open_hold_ms = 5000;

    // Servonun bir uctan digerine gitmesi icin darbenin surdurulecegi sure.
    // Kapanma hareketi icin kullanilir; erken kesilirse kapak yolun ortasinda
    // kalir.
    int travel_ms = 1200;

    // travel_ms sonunda darbe kesilsin mi? Kesilirse servo bosa gecer: akim
    // cekmez, isinmaz ve titremez - ucus boyunca surekli tutmasindan iyidir.
    // Duzenek konumunu kendi basina koruyamiyorsa false yapin.
    bool idle_after_move = true;
};

// Yuk birakma duzenegi.
struct DropConfig {
    bool enabled = true;

    // /dev/gpiochipN. Pi 4 ve guncel Pi 5 cekirdeklerinde 0, eski Bookworm
    // Pi 5 cekirdeklerinde 4. Acilamazsa digeri otomatik denenir.
    int chip = 0;

    // Acilista servolari kapali konuma surer. Varsayilan kapali: aksi halde
    // yazilim her acildiginda servolar kendiliginden hareket eder. Servolar
    // yalnizca drop komutu geldiginde calismali; goz zaten kapali baslatiliyorsa
    // bu harekete gerek yok. Duzenek acilista bilinmeyen bir konumda kalabiliyorsa
    // true yapin.
    bool close_on_start = false;

    std::vector<ServoConfig> servos{
        ServoConfig{1, 20},
        ServoConfig{2, 21},
    };
};

// Gorev yuklemesinde kullanilan varsayilanlar.
struct MissionConfig {
    // Waypoint kabul yaricapi (MAV_CMD_NAV_WAYPOINT param2).
    //
    // PX4 cok rotorluda bir waypoint'ten gecerken tasinabilecek en yuksek hiz
    //     v_max = sqrt(MPC_ACC_HOR * kabul_yaricapi * tan(alpha / 2))
    // ile sinirlidir (alpha = gelen ve giden bacak arasindaki ac; duz gidiste
    // 180 derece, keskin donuste kucuk). Yani yaricap kucukse arac waypoint'i
    // tutturabilmek icin YAVASLAR - istenen hiz ne olursa olsun.
    //
    // MAVSDK, deger verilmediginde bunu 3 m'ye sabitler; bu PX4'un kendi
    // NAV_ACC_RAD varsayilanindan (10 m) bile dardir. Varsayilani 10 m yaparak
    // araci kendi ayarindan daha sikiya zorlamiyoruz.
    //
    // Buyutmek hizi artirir ama waypoint'i daha genis bir koridordan gecmek
    // demektir; keskin donuslerde kose kesilir. GCS waypoint bazinda
    // "acceptance_radius" gonderirse o deger kazanir.
    float acceptance_radius_m = 10.0f;

    // Yalnizca yukleme sonrasi teshis ciktisi icin: aracin MPC_ACC_HOR degeri.
    // Ucusu etkilemez, sadece hangi waypoint'te hangi hiza dusulecegini
    // hesaplayip log'a basmak icin kullanilir.
    float horizontal_accel_m_s2 = 3.0f;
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

        if (config_json.contains("drop") && config_json["drop"].is_object()) {
            loadDropConfig(config_json["drop"]);
        }

        if (config_json.contains("mission") && config_json["mission"].is_object()) {
            loadMissionConfig(config_json["mission"]);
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
    DropConfig drop;
    MissionConfig mission;

private:
    void loadMissionConfig(const nlohmann::json& j) {
        readFloatRange(j, "acceptance_radius_m", mission.acceptance_radius_m, 0.5f, 200.0f);
        readFloatRange(j, "horizontal_accel_m_s2", mission.horizontal_accel_m_s2, 0.5f, 20.0f);
    }

    static void readFloatRange(const nlohmann::json& j, const char* key, float& out, float min,
                               float max) {
        if (!j.contains(key) || !j[key].is_number()) {
            return;
        }
        const float value = j[key].get<float>();
        if (!(value >= min && value <= max)) {
            std::cerr << "ConfigManager: mission." << key << " out of range (" << value
                      << "), keeping " << out << ".\n";
            return;
        }
        out = value;
    }

    void loadPhotoStreamConfig(const nlohmann::json& j) {
        readBool(j, "enabled", photo_stream.enabled);
        readInt(j, "photo_stream", "port", photo_stream.port, 1, 65535);
        readInt(j, "photo_stream", "send_timeout_ms", photo_stream.send_timeout_ms, 1000, 120000);
        readInt(j, "photo_stream", "max_clients", photo_stream.max_clients, 1, 32);
    }

    // Servo listesi tamamen degistirilir, birlestirilime yapilmaz: kismen gecerli
    // bir liste yuzunden yanlis pine darbe gonderilmesindense varsayilanlara
    // donmek daha guvenli.
    void loadDropConfig(const nlohmann::json& j) {
        readBool(j, "enabled", drop.enabled);
        readBool(j, "close_on_start", drop.close_on_start);
        readInt(j, "drop", "chip", drop.chip, 0, 16);

        if (!j.contains("servos")) {
            return;
        }
        if (!j["servos"].is_array()) {
            std::cerr << "ConfigManager: drop.servos is not an array, keeping defaults.\n";
            return;
        }

        std::vector<ServoConfig> servos;
        for (const auto& item : j["servos"]) {
            if (!item.is_object()) {
                std::cerr << "ConfigManager: drop.servos entry is not an object, skipping.\n";
                continue;
            }
            if (!item.contains("drop_id") || !item["drop_id"].is_number_integer() ||
                !item.contains("gpio") || !item["gpio"].is_number_integer()) {
                std::cerr << "ConfigManager: drop.servos entry missing integer 'drop_id'/'gpio', "
                             "skipping.\n";
                continue;
            }

            ServoConfig servo;
            servo.drop_id = item["drop_id"].get<int>();
            servo.gpio = item["gpio"].get<int>();
            if (servo.drop_id <= 0 || servo.gpio < 0 || servo.gpio > 53) {
                std::cerr << "ConfigManager: drop.servos entry has out-of-range drop_id ("
                          << servo.drop_id << ") or gpio (" << servo.gpio << "), skipping.\n";
                continue;
            }

            readInt(item, "drop.servos", "closed_pulse_us", servo.closed_pulse_us, 500, 2500);
            readInt(item, "drop.servos", "open_pulse_us", servo.open_pulse_us, 500, 2500);
            readInt(item, "drop.servos", "open_hold_ms", servo.open_hold_ms, 100, 60000);
            readInt(item, "drop.servos", "travel_ms", servo.travel_ms, 50, 10000);
            readBool(item, "idle_after_move", servo.idle_after_move);

            // Ayni drop_id iki kez tanimlanirsa hangi pinin surulecegi belirsiz
            // olurdu; ayni pin iki drop_id'ye baglanirsa bir goz digerini acardi.
            bool duplicate = false;
            for (const auto& existing : servos) {
                if (existing.drop_id == servo.drop_id) {
                    std::cerr << "ConfigManager: duplicate drop.servos drop_id " << servo.drop_id
                              << ", skipping.\n";
                    duplicate = true;
                } else if (existing.gpio == servo.gpio) {
                    std::cerr << "ConfigManager: drop.servos gpio " << servo.gpio
                              << " is already used by drop_id " << existing.drop_id
                              << ", skipping.\n";
                    duplicate = true;
                }
            }
            if (duplicate) {
                continue;
            }

            servos.push_back(servo);
        }

        if (servos.empty()) {
            std::cerr << "ConfigManager: drop.servos has no valid entry, keeping defaults.\n";
            return;
        }
        drop.servos = servos;
    }

    void loadCameraConfig(const nlohmann::json& j) {
        readBool(j, "enabled", camera.enabled);

        if (j.contains("type") && j["type"].is_string()) {
            std::string type_str = j["type"].get<std::string>();
            if (type_str == "csi") {
                camera.type = CameraType::CSI;
            } else if (type_str == "usb") {
                camera.type = CameraType::USB;
            } else {
                std::cerr << "ConfigManager: Unknown camera.type '" << type_str
                          << "' (expected 'csi' or 'usb'), keeping 'csi'.\n";
            }
        }

        readString(j, "output_dir", camera.output_dir);
        readInt(j, "camera", "width", camera.width, 64, 20000);
        readInt(j, "camera", "height", camera.height, 64, 20000);
        readInt(j, "camera", "quality", camera.quality, 1, 100);
        readString(j, "autofocus_mode", camera.autofocus_mode);
        readFloat(j, "lens_position", camera.lens_position);
        readBool(j, "full_res_preview", camera.full_res_preview);
        readInt(j, "camera", "capture_timeout_ms", camera.capture_timeout_ms, 500, 120000);
        readInt(j, "camera", "startup_timeout_ms", camera.startup_timeout_ms, 500, 120000);
        readString(j, "binary", camera.binary);
        readString(j, "extra_args", camera.extra_args);

        if (camera.autofocus_mode != "manual" && camera.autofocus_mode != "auto" &&
            camera.autofocus_mode != "continuous") {
            std::cerr << "ConfigManager: Unknown camera.autofocus_mode '" << camera.autofocus_mode
                      << "', falling back to 'manual'.\n";
            camera.autofocus_mode = "manual";
        }

        if (j.contains("usb")) {
            if (j["usb"].is_object()) {
                loadUsbCameraConfig(j["usb"]);
            } else {
                std::cerr << "ConfigManager: camera.usb is not an object, keeping defaults.\n";
            }
        }
    }

    void loadUsbCameraConfig(const nlohmann::json& j) {
        readString(j, "device", camera.usb.device);
        readInt(j, "camera.usb", "width", camera.usb.width, 64, 20000);
        readInt(j, "camera.usb", "height", camera.usb.height, 64, 20000);
        readString(j, "format", camera.usb.format);
        readInt(j, "camera.usb", "fps", camera.usb.fps, 1, 240);
        readInt(j, "camera.usb", "buffer_count", camera.usb.buffer_count, 2, 32);
        readInt(j, "camera.usb", "warmup_ms", camera.usb.warmup_ms, 0, 30000);

        if (camera.usb.format != "auto" && camera.usb.format != "MJPG" &&
            camera.usb.format != "YUYV") {
            std::cerr << "ConfigManager: Unknown camera.usb.format '" << camera.usb.format
                      << "' (expected 'auto', 'MJPG' or 'YUYV'), falling back to 'auto'.\n";
            camera.usb.format = "auto";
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

    static void readInt(const nlohmann::json& j, const char* section, const char* key, int& out,
                        int min, int max) {
        if (!j.contains(key) || !j[key].is_number_integer()) {
            return;
        }
        const int value = j[key].get<int>();
        if (value < min || value > max) {
            std::cerr << "ConfigManager: " << section << "." << key << " out of range (" << value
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