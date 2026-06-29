#pragma once
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/system.hpp>
#include <iostream>
#include <thread>
#include <chrono>
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"

class ConnectionManager {
public:
    ConnectionManager(EventBus& bus) : bus(bus) {}
    ~ConnectionManager() = default;
    bool connect(mavsdk::Mavsdk& mavsdk);
    void disconnect(){}
    bool getConnectionStatus() const { return isConnected; }
    void setConnectionUrl(const std::string& url) { connection_url = url; }
    bool send(const std::string& payload);

private:
    EventBus& bus;
    bool isConnected = false;
    std::string connection_url = "udp://:14540";
};