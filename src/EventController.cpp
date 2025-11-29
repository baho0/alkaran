#include "EventController.h"

void EventController::init(EventBus& bus) {
    bus.subscribe<PositionEvent>([this](const PositionEvent& event) {
        this->onPositionEvent(event);
        this->gcsMessageHandler->getTelemetryData()->latitude = event.latitude;
        this->gcsMessageHandler->getTelemetryData()->longitude = event.longitude;
        this->gcsMessageHandler->getTelemetryData()->altitude = event.altitude;
        this->gcsMessageHandler->updateMessage();
    });

    bus.subscribe<TakeoffRequestEvent>([this](const TakeoffRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Takeoff Request Event to altitude " << event.altitude << "\n";
            TakeoffCommand takeoffCommand;
            takeoffCommand.execute(this->mavsdk, static_cast<float>(event.altitude));
        }
    });

    bus.subscribe<ArmRequestEvent>([this](const ArmRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Arm Request Event\n";
            ArmingCommand armingCommand;
            armingCommand.execute(this->mavsdk);
        }
    });

    bus.subscribe<DroneConnectedEvent>([this](const DroneConnectedEvent& event) {
        std::cout << "EventController: Drone connected with System ID: " << event.system_id << "\n";
        missionHandler->initializeMissionPlugin();
    });

    bus.subscribe<GCSDataReceivedEvent>([this](const GCSDataReceivedEvent& event) {
        if (this->gcsParser) {
            this->gcsParser->parseData(event.data);
        }
    });

    bus.subscribe<DisarmRequestEvent>([this](const DisarmRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Disarm Request Event\n";
            DisarmCommand disarmCommand;
            disarmCommand.execute(this->mavsdk);
        }
    });

    bus.subscribe<LandRequestEvent>([this](const LandRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Land Request Event\n";
            LandingCommand landingCommand;
            landingCommand.execute(this->mavsdk);
        }
    });

    bus.subscribe<RtlRequestEvent>([this](const RtlRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing RTL Request Event\n";
            RtlCommand rtlCommand;
            rtlCommand.execute(this->mavsdk);
        }
    });

    bus.subscribe<GCSConnectedEvent>([this](const GCSConnectedEvent& event) {
        std::cout << "EventController: GCS connected with Client FD: " << event.client_fd << "\n";
    });

    bus.subscribe<MissionReceivedEvent>([this](const MissionReceivedEvent& event) {
        if (this->missionHandler) {
            std::cout << "EventController: Processing Mission Received Event with " << event.waypoints.size() << " waypoints for mission_id: " << event.mission_id << "\n";
            MavMission mission;
            for (const auto& wp : event.waypoints) {
                mission.addMissionItem(wp);
            }
            this->missionHandler->addMission(event.mission_id, mission);
            std::cout << "EventController: Mission '" << event.mission_id << "' added successfully. Use mission_upload command to upload it.\n";
        }
    });

    bus.subscribe<MissionUploadRequestEvent>([this](const MissionUploadRequestEvent& event) {
        if (this->missionHandler) {
            std::cout << "EventController: Processing Mission Upload Request Event for mission_id " << event.mission_id << "\n";
            this->missionHandler->uploadMission(event.mission_id);
        }
    });

    bus.subscribe<MissionStartRequestEvent>([this](const MissionStartRequestEvent& event) {
        if (this->missionHandler) {
            std::cout << "EventController: Processing Mission Start Request Event for mission_id " << event.mission_id << "\n";
            this->missionHandler->startMission(event.mission_id);
        }
    });

}

void EventController::onPositionEvent(const PositionEvent& event) {
    //std::cout << "EventController: Received Position Event - Latitude: " << event.latitude
    //          << ", Longitude: " << event.longitude
    //          << ", Altitude: " << event.altitude << "\n";
}