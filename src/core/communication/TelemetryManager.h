#pragma once
#include <mavsdk/mavsdk.h>
#include <mavsdk/system.h>
#include <mavsdk/plugins/telemetry/telemetry.h>
#include <iostream>
#include <iomanip>
#include <memory>
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"

class TelemetryManager {
public:
    TelemetryManager(mavsdk::Mavsdk& mavsdk, EventBus& bus) : mavsdk(mavsdk), bus(bus) {

    }

    ~TelemetryManager() = default;

    void startTelemetry() {

        while(listenTelemetry){
            if(!isSubscribed && !mavsdk.systems().empty()){
                this->telemetry = std::make_unique<mavsdk::Telemetry>(mavsdk.systems().at(0));
                telemetry->subscribe_position([this](mavsdk::Telemetry::Position position) {
                    bus.publish(PositionEvent{
                        position.latitude_deg,
                        position.longitude_deg,
                        position.absolute_altitude_m
                    });
                });
                isSubscribed = true;
            }
        }
    }

    void setListenTelemetry(bool listen) {
        listenTelemetry = listen;
    }

    void stopTelemetry() {
        listenTelemetry = false;
    }
private:
    bool listenTelemetry = true;
    bool isSubscribed = false;
    mavsdk::Mavsdk& mavsdk;
    std::unique_ptr<mavsdk::Telemetry> telemetry;
    EventBus& bus;
};