#pragma once
#include <mavsdk/mavsdk.h>
#include <mavsdk/system.h>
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
private:
    EventBus& bus;
    bool isConnected = false;
};