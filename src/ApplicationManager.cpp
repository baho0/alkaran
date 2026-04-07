#include "ApplicationManager.h"

void ApplicationManager::initialize() {
    this->bus = std::make_unique<EventBus>();
    this->configManager = std::make_unique<ConfigManager>();
    this->configManager->loadConfig("config.json");
    this->connectionManager = std::make_unique<ConnectionManager>(*bus);
    this->commandManager =  std::make_unique<CommandManager>();
    this->telemetryManager = std::make_unique<TelemetryManager>(mavsdk, *bus);
    this->eventController = std::make_unique<EventController>(*bus, mavsdk);
    this->gcsConnectionManager = std::make_unique<GCSConnectionManager>(this->configManager->gcs_port, *bus);
    this->missionHandler = std::make_unique<MissionHandler>(mavsdk, *bus);
    this->gcsParser = std::make_unique<GCSParser>(*bus);
    this->gcsMessageHandler = std::make_unique<GCSMessageHandler>(*bus);

    CompetitionConfig cc;
    cc.server_host       = this->configManager->comp_server_host;
    cc.server_port       = this->configManager->comp_server_port;
    cc.team_number       = this->configManager->comp_team_number;
    cc.username          = this->configManager->comp_username;
    cc.password          = this->configManager->comp_password;
    cc.telemetry_hz      = this->configManager->comp_telemetry_hz;
    cc.max_distance_m    = this->configManager->ts_max_distance;

    cc.lock_time_s = this->configManager->ts_navigate_timeout;
    cc.lock_time_s = this->configManager->ts_navigate_timeout;
    cc.weights.w_distance    = this->configManager->w_dist;
    cc.weights.w_heading     = this->configManager->w_hdg;
    cc.weights.w_closing     = this->configManager->w_cls;
    cc.weights.w_rival_slow  = this->configManager->w_slow;
    cc.weights.w_hss_penalty = this->configManager->w_hss;
    cc.weights.w_altitude    = this->configManager->w_alt;
    this->competitionLoop = std::make_unique<CompetitionLoop>(*bus, cc);
}

void ApplicationManager::configure() {
    this->connectionManager->setConnectionUrl(this->configManager->default_connection_url);
}

void ApplicationManager::run() {
    this->eventController->commandManager = this->commandManager.get();
    this->eventController->telemetryManager = this->telemetryManager.get();
    this->eventController->connectionManager = this->connectionManager.get();
    this->eventController->gcsConnectionManager = this->gcsConnectionManager.get();
    this->eventController->gcsParser = this->gcsParser.get();
    this->eventController->missionHandler = this->missionHandler.get();
    this->eventController->gcsMessageHandler = this->gcsMessageHandler.get();
    this->eventController->configManager = this->configManager.get();
    this->eventController->competitionLoop = this->competitionLoop.get();

    this->competitionLoop->gcsMessageHandler = this->gcsMessageHandler.get();

    std::thread connectionThread([this]() {
        if (this->connectionManager->connect(this->mavsdk)) {
            
        }
    });
    connectionThread.detach();

    std::thread gcsThread([this]() {
        while (true) {
            if (this->gcsConnectionManager->start()) {
                std::thread receiveThread([this]() {
                    while (this->gcsConnectionManager->isConnected()) {
                        this->gcsConnectionManager->receiveData();
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    }
                });
                
                while (this->gcsConnectionManager->isConnected()) {
                    this->gcsConnectionManager->sendData(this->gcsMessageHandler->getMessageJson().dump() + "\n");
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
                
                if (receiveThread.joinable()) {
                    receiveThread.join();
                }
                
                std::cout << "GCSConnectionManager: Connection lost, waiting for reconnection...\n";
                std::this_thread::sleep_for(std::chrono::seconds(1));
            } else {
                std::this_thread::sleep_for(std::chrono::seconds(2));
            }
        }
    });
    
    std::thread telemetryThread([this]() {
        this->telemetryManager->startTelemetry();
    });

    gcsThread.join(); 
    telemetryThread.join();
}