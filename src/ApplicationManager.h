#pragma once

#include <memory>
#include <functional>
#include "core/connection/ConnectionManager.h"
#include "core/communication/TelemetryManager.h"
#include "core/connection/gcs/GCSConnectionManager.h"
#include "core/communication/gcs/GCSParser.h"
#include "core/command/CommandManager.h"
#include "core/mission/MissionHandler.h"
#include "core/communication/gcs/GCSMessageHandler.h"
#include "core/camera/CameraManager.h"
#include "core/camera/PhotoStreamServer.h"
#include "core/drop/DropManager.h"
#include "core/config/ConfigManager.h"
#include "core/eventbus/EventBus.h"
#include "EventController.h"
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/system.hpp>

using namespace mavsdk;

class ApplicationManager {
public:
    void run();
    ApplicationManager(){
        initialize();
        configure();
    }
    ~ApplicationManager() = default;

private:
    std::unique_ptr<ConnectionManager> connectionManager;
    std::unique_ptr<CommandManager> commandManager;
    std::unique_ptr<TelemetryManager> telemetryManager;
    std::unique_ptr<EventBus> bus;
    std::unique_ptr<EventController> eventController;
    std::unique_ptr<GCSConnectionManager> gcsConnectionManager;
    std::unique_ptr<GCSParser> gcsParser;
    std::unique_ptr<MissionHandler> missionHandler;
    std::unique_ptr<GCSMessageHandler> gcsMessageHandler;
    std::unique_ptr<ConfigManager> configManager;
    // DIKKAT: cameraManager'dan ONCE bildirilmeli. Uyeler ters sirada yok
    // edilir; boylece once kamera is parcacigi durur, sonra ona olay yayinlayan
    // akis sunucusu kapanir.
    std::unique_ptr<PhotoStreamServer> photoStreamServer;
    std::unique_ptr<CameraManager> cameraManager;
    std::unique_ptr<DropManager> dropManager;
    Mavsdk mavsdk{Mavsdk::Configuration{ComponentType::CompanionComputer}};
    void initialize();
    void configure();
    // Thread govdelerini sarar: kacan bir exception surecin cokmesine degil
    // loglanmasina yol acar.
    static void runGuarded(const char* threadName, const std::function<void()>& body);
};