#pragma once

#include "core/command/CommandManager.h"
#include "core/communication/TelemetryManager.h"
#include "core/connection/ConnectionManager.h"
#include "core/connection/gcs/GCSConnectionManager.h"
#include "core/communication/gcs/GCSMessageHandler.h"
#include "core/communication/gcs/GCSParser.h"
#include "core/config/ConfigManager.h"
#include "core/mission/MissionHandler.h"
#include "core/eventbus/EventBus.h"
#include "core/eventbus/Events.h"
#include <atomic>

class EventController {
public:
    EventController(EventBus& bus, mavsdk::Mavsdk& mavsdk): bus(bus), mavsdk(mavsdk) {
        this->init(bus);
    }
    ~EventController() = default;

    // Bu isaretciler ApplicationManager tarafindan baglanir. Ilk degerleri
    // nullptr olmali: init() constructor icinde abone oldugu icin, baglanmadan
    // once bir olay gelirse belirsiz degerli bir isaretci "if (ptr)" kontrolunu
    // gecip cokerdi.
    CommandManager* commandManager = nullptr;
    TelemetryManager* telemetryManager = nullptr;
    ConnectionManager* connectionManager = nullptr;
    GCSConnectionManager* gcsConnectionManager = nullptr;
    GCSParser* gcsParser = nullptr;
    MissionHandler* missionHandler = nullptr;
    GCSMessageHandler* gcsMessageHandler = nullptr;
    ConfigManager* configManager = nullptr;


private:
    // Slots
    void onPositionEvent(const PositionEvent& event);
    void onGotoRequest(const GotoRequestEvent& event);
    // Basit "komut kabul edildi mi" cevaplarini GCS'e gonderir.
    void sendCommandResult(const char* type, bool success, const std::string& message);
    //
    void init(EventBus& bus);
    EventBus& bus;
    mavsdk::Mavsdk& mavsdk;

    // Son bilinen konum. "goto" komutu goreli irtifayi AMSL'e cevirmek icin
    // (AMSL - goreli) referansina ihtiyac duyar. Telemetri MAVSDK
    // thread'lerinden, goto ise GCS thread'inden geldigi icin atomic.
    std::atomic<bool> havePosition{false};
    std::atomic<double> lastAbsoluteAltitude{0.0};
    std::atomic<double> lastRelativeAltitude{0.0};
};