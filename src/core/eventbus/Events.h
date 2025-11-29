#pragma once

#include "../mission/Waypoint.h"
#include <string>
#include <vector>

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

struct MissionUploadRequestEvent {
    std::string mission_id;
};

struct MissionStartRequestEvent {
    std::string mission_id;
};