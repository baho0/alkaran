#include "ApplicationManager.h"

#include <exception>

void ApplicationManager::initialize() {
    this->bus = std::make_unique<EventBus>();
    this->configManager = std::make_unique<ConfigManager>();
    this->configManager->loadConfig("config.json");
    this->connectionManager = std::make_unique<ConnectionManager>(*bus);
    this->commandManager =  std::make_unique<CommandManager>();
    this->telemetryManager = std::make_unique<TelemetryManager>(mavsdk, *bus);
    this->eventController = std::make_unique<EventController>(*bus, mavsdk);
    this->gcsConnectionManager = std::make_unique<GCSConnectionManager>(this->configManager->gcs_port, *bus);
    this->missionHandler =
        std::make_unique<MissionHandler>(mavsdk, *bus, this->configManager->mission);
    this->gcsParser = std::make_unique<GCSParser>(*bus, this->configManager->mission);
    this->gcsMessageHandler = std::make_unique<GCSMessageHandler>(*bus);
    this->photoStreamServer =
        std::make_unique<PhotoStreamServer>(*bus, this->configManager->photo_stream);
    this->cameraManager = std::make_unique<CameraManager>(*bus, this->configManager->camera);
    this->dropManager = std::make_unique<DropManager>(*bus, this->configManager->drop);

    // Baglanti islemi run() yerine burada yapilir: EventController constructor'da
    // olaylara abone oluyor, dolayisiyla ilk olay gelmeden once tum isaretciler
    // bagli olmali.
    this->eventController->commandManager = this->commandManager.get();
    this->eventController->telemetryManager = this->telemetryManager.get();
    this->eventController->connectionManager = this->connectionManager.get();
    this->eventController->gcsConnectionManager = this->gcsConnectionManager.get();
    this->eventController->gcsParser = this->gcsParser.get();
    this->eventController->missionHandler = this->missionHandler.get();
    this->eventController->gcsMessageHandler = this->gcsMessageHandler.get();
    this->eventController->configManager = this->configManager.get();
}

void ApplicationManager::configure() {
    this->connectionManager->setConnectionUrl(this->configManager->default_connection_url);
}

// Bir thread'den kacan exception std::terminate cagirir. Her thread govdesi
// bu sarmalayici ile calistirilir: hata loglanir, surec ayakta kalir.
void ApplicationManager::runGuarded(const char* threadName, const std::function<void()>& body) {
    try {
        body();
    } catch (const std::exception& e) {
        std::cerr << "ApplicationManager: " << threadName << " thread stopped with exception: "
                  << e.what() << "\n";
    } catch (...) {
        std::cerr << "ApplicationManager: " << threadName << " thread stopped with unknown exception\n";
    }
}

void ApplicationManager::run() {
    // Kameradan ONCE baslatilir: ilk cekim olayi yayinlanmadan once akis
    // sunucusu abone olmus olmali, aksi halde ilk fotograf sessizce kaybolur.
    runGuarded("photo-stream-start", [this]() { this->photoStreamServer->start(); });

    // Kamerayi hemen isit: ilk waypoint'e gelindiginde sensor coktan akiyor
    // ve 3A yakinsamis olur, cekim soguk baslatma yasamaz.
    runGuarded("camera-start", [this]() { this->cameraManager->start(); });

    // GPIO'yu erken al: pin baska bir surec tarafindan tutuluyorsa bu ucusta
    // hic birakma yapilamayacagi kalkistan once loglanmis olur.
    runGuarded("drop-start", [this]() { this->dropManager->start(); });

    std::thread connectionThread([this]() {
        runGuarded("connection", [this]() {
            this->connectionManager->connect(this->mavsdk);
        });
    });
    connectionThread.detach();

    std::thread gcsThread([this]() {
        runGuarded("gcs", [this]() {
            while (true) {
                if (!this->gcsConnectionManager->start()) {
                    std::this_thread::sleep_for(std::chrono::seconds(2));
                    continue;
                }

                std::thread receiveThread([this]() {
                    runGuarded("gcs-receive", [this]() {
                        while (this->gcsConnectionManager->isConnected()) {
                            this->gcsConnectionManager->receiveData();
                            std::this_thread::sleep_for(std::chrono::milliseconds(10));
                        }
                    });
                });

                // Gonderim dongusu bir sekilde patlarsa bile receiveThread join
                // edilmeden yok edilmemeli; edilirse std::terminate cagrilir.
                runGuarded("gcs-send", [this]() {
                    while (this->gcsConnectionManager->isConnected()) {
                        this->gcsConnectionManager->sendData(
                            this->gcsMessageHandler->getMessageString() + "\n");
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                });

                this->gcsConnectionManager->disconnect(); // receive thread'in cikmasini garanti et
                if (receiveThread.joinable()) {
                    receiveThread.join();
                }

                std::cout << "GCSConnectionManager: Connection lost, waiting for reconnection...\n";
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        });
    });

    std::thread telemetryThread([this]() {
        runGuarded("telemetry", [this]() {
            this->telemetryManager->startTelemetry();
        });
    });

    gcsThread.join();
    telemetryThread.join();
}
