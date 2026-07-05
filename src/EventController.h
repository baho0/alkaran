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
#include "core/command/commands/GoToCommand.h"
#include <mavsdk/plugins/offboard/offboard.h>   // ← EKLENDI: dik dalis set_attitude icin
#include <memory>

class CompetitionLoop;

class EventController {
public:
    EventController(EventBus& bus, mavsdk::Mavsdk& mavsdk) : bus(bus), mavsdk(mavsdk) {
        this->init(bus);
    }
    ~EventController() = default;

    CommandManager* commandManager;
    TelemetryManager* telemetryManager;
    ConnectionManager* connectionManager;
    GCSConnectionManager* gcsConnectionManager;
    GCSParser* gcsParser;
    MissionHandler* missionHandler;
    GCSMessageHandler* gcsMessageHandler;
    ConfigManager* configManager;
    CompetitionLoop* competitionLoop = nullptr;

private:
    void onPositionEvent(const PositionEvent& event);
    void init(EventBus& bus);

    EventBus& bus;
    mavsdk::Mavsdk& mavsdk;

    // ← EKLENDI: Kamikaze dik dalis Offboard plugin'i. Ilk OffboardStartEvent'te
    //   lazy-init edilir (sistem o ana kadar baglanmis olur).
    std::shared_ptr<mavsdk::Offboard> offboard_;
};