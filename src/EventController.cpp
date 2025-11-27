#include "EventController.h"

void EventController::init(EventBus& bus) {
    bus.subscribe<PositionEvent>([this](const PositionEvent& event) {
        this->onPositionEvent(event);
    });

    bus.subscribe<TakeoffRequestEvent>([this](const TakeoffRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Takeoff Request Event to altitude " << event.altitude << "\n";
            this->commandManager->executeCommand(CommandType::TAKEOFF, this->mavsdk);
        }
    });

    bus.subscribe<ArmRequestEvent>([this](const ArmRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Arm Request Event\n";
            this->commandManager->executeCommand(CommandType::ARMING, this->mavsdk);
        }
    });

    bus.subscribe<DroneConnectedEvent>([this](const DroneConnectedEvent& event) {
        std::cout << "EventController: Drone connected with System ID: " << event.system_id << "\n";
    });

    bus.subscribe<GCSDataReceivedEvent>([this](const GCSDataReceivedEvent& event) {
        if (this->gcsParser) {
            this->gcsParser->parseData(event.data);
        }
    });

    bus.subscribe<DisarmRequestEvent>([this](const DisarmRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Disarm Request Event\n";
            this->commandManager->executeCommand(CommandType::DISARM, this->mavsdk);
        }
    });

    bus.subscribe<LandRequestEvent>([this](const LandRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Land Request Event\n";
            this->commandManager->executeCommand(CommandType::LANDING, this->mavsdk);
        }
    });
}

void EventController::onPositionEvent(const PositionEvent& event) {
    //std::cout << "EventController: Received Position Event - Latitude: " << event.latitude
    //          << ", Longitude: " << event.longitude
    //          << ", Altitude: " << event.altitude << "\n";
}