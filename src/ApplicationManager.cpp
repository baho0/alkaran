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
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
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