#pragma once

#include "../mission/Waypoint.h"
#include <string>
#include <vector>
#include <mavsdk/plugins/telemetry/telemetry.hpp>
#include <mavsdk/mavsdk.hpp>

struct PositionEvent {
    double latitude = 0.0;
    double longitude = 0.0;
    // AMSL yalnizca dahili cevrimler icindir (goto_location AMSL ister).
    // GCS'e ve fotograf etiketlerine goreli irtifa gider.
    double altitude = 0.0;          // AMSL (deniz seviyesinden)
    double relative_altitude = 0.0; // kalkis noktasina gore
};

struct TakeoffRequestEvent {
    double altitude;
};

struct DroneConnectedEvent {
    int system_id;
};

struct GCSConnectedEvent {
    int client_fd;
};

struct GCSDisconnectedEvent {
    int client_fd;
};

struct GCSDataReceivedEvent {
    std::string data;
};

struct ArmRequestEvent {
};

struct DisarmRequestEvent {
};

struct LandRequestEvent {
};

struct LandResultEvent {
    bool success = false;
    std::string message;
};

struct RtlRequestEvent {

};

struct RtlResultEvent {
    bool success = false;
    std::string message;
};

// Araci Hold/Loiter moduna alma istegi (mevcut konumda bekle).
struct HoldRequestEvent {
};

struct HoldResultEvent {
    bool success = false;
    std::string message;
};

struct MissionReceivedEvent {
    std::vector<Waypoint> waypoints;
    std::string mission_id = "default";
};

struct ChangeSpeedEvent {
    float speed_m_s;
};

struct MissionUploadRequestEvent {
    std::string mission_id;
};

struct MissionStartRequestEvent {
    std::string mission_id;
};

// Yukleme/baslatma sonucu GCS'e bildirilir; aksi halde yer istasyonu
// gorevin araca gercekten gidip gitmedigini hic ogrenemez.
struct MissionUploadResultEvent {
    std::string mission_id;
    bool success = false;
    std::string message;
};

struct MissionStartResultEvent {
    std::string mission_id;
    bool success = false;
    std::string message;
};


struct BatteryEvent {
    float remaining_percent;
    float voltage_v;
};

struct FlightModeEvent {
    std::string mode;
};

// Alanlar mavsdk::Telemetry::Health ile birebir ayni sirada olmali; MAVSDK'da
// is_level_calibration_ok yok, yerine is_armable var.
struct HealthEvent {
    bool is_gyrometer_calibration_ok = false;
    bool is_accelerometer_calibration_ok = false;
    bool is_magnetometer_calibration_ok = false;
    bool is_local_position_ok = false;
    bool is_global_position_ok = false;
    bool is_home_position_ok = false;
    bool is_armable = false;
};

struct AttitudeEvent {
    double yaw;
    double pitch;
    double roll;
};

struct GpsInfoEvent {
    int num_satellites;
};

struct RawGpsEvent {
    double velocity_m_s;
};

struct VehicleTypeEvent {
    std::string vehicle_type;
};
struct Px4StatusEvent {
    std::string severity; 
    std::string text;      
};

struct SetHomeRequestEvent {
};

// GCS'ten gelen "belirtilen noktaya git" istegi.
// DIKKAT: MAVSDK goto_location AMSL (mutlak) irtifa ister. GCS genelde goreli
// irtifa gonderdigi icin cevrim EventController'da yapilir; bu olay ham istegi
// tasir.
struct GotoRequestEvent {
    double latitude = 0.0;
    double longitude = 0.0;
    double altitude = 0.0;
    bool altitude_is_relative = true; // varsayilan: kalkis noktasina gore
    float yaw_deg = 0.0f;
    bool has_yaw = false;             // false -> yaw degistirilmez (NaN)
};

struct GotoResultEvent {
    bool success = false;
    std::string message;
    double latitude = 0.0;
    double longitude = 0.0;
    double absolute_altitude = 0.0; // araca gercekten gonderilen AMSL irtifa
};

// GCS'ten gelen yuk birakma istegi. drop_id yuk gozunu secer; hangi gozun
// hangi GPIO pinine bagli oldugu config.json'daki drop.servos listesinden
// gelir (varsayilan: 1 -> GPIO 20, 2 -> GPIO 21).
struct DropRequestEvent {
    int drop_id = 0;
};

struct DropResultEvent {
    int drop_id = 0;
    bool success = false;
    std::string message;
};

// Waypoint'e ulasildiginda (veya GCS'ten manuel olarak) fotograf istegi.
struct PhotoCaptureRequestEvent {
    int waypoint_index = -1; // -1 = manuel/GCS tetiklemesi
    std::string mission_id;
};

// Cekim gercekten basladi (istek kuyruktan alinip islenmeye baslandi).
// Her PhotoCaptureStartedEvent'i mutlaka bir PhotoCapturedEvent ya da
// PhotoCaptureFailedEvent izler; akis sunucusu cerceveyi buna gore acip
// kapatir.
struct PhotoCaptureStartedEvent {
    int waypoint_index = -1;
    std::string mission_id;
};

struct PhotoCapturedEvent {
    std::string path;
    int waypoint_index = -1;
    std::string mission_id;
    double latitude = 0.0;
    double longitude = 0.0;
    double altitude = 0.0;  // goreli irtifa (kalkis noktasina gore)
    bool geotagged = false; // GPS EXIF gomulebildi mi
};

struct PhotoCaptureFailedEvent {
    int waypoint_index = -1;
    std::string mission_id;
    std::string reason;
};