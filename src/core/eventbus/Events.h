#pragma once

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