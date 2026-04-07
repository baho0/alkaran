#pragma once

#include "../mission/Waypoint.h"
#include <string>
#include <vector>
#include <mavsdk/plugins/telemetry/telemetry.h>
#include <mavsdk/mavsdk.h>

struct PositionEvent {
    double latitude;
    double longitude;
    double altitude;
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

struct RtlRequestEvent {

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


struct BatteryEvent {
    float remaining_percent;
    float voltage_v;
};

struct FlightModeEvent {
    std::string mode;
};

struct HealthEvent {
    bool is_gyrometer_calibration_ok;
    bool is_accelerometer_calibration_ok;
    bool is_magnetometer_calibration_ok;
    bool is_level_calibration_ok;
    bool is_local_position_ok;
    bool is_global_position_ok;
    bool is_home_position_ok;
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
    double lat;
    double lon;
    double alt;
    bool use_current = true; // true: mevcut pozisyonu kullan, false: verilen lat/lon/alt kullan
};
struct GoToRequestEvent {
    double lat;
    double lon;
    double alt;
};

struct CompetitionStartEvent {};
struct CompetitionStopEvent {};