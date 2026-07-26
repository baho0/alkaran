
#include "EventController.h"
#include "core/connection/ConnectionManager.h"
#include "core/eventbus/EventBus.h"
#include "core/eventbus/Events.h"

using nlohmann::json;


void EventController::init(EventBus& bus) {
    bus.subscribe<PositionEvent>([this](const PositionEvent& event) {
        this->onPositionEvent(event);
        if (!this->gcsMessageHandler) {
            return;
        }
        this->gcsMessageHandler->updateTelemetry([&event](TelemetryData& telemetry) {
            telemetry.latitude = event.latitude;
            telemetry.longitude = event.longitude;
            telemetry.altitude = event.altitude;
        });
    });

    bus.subscribe<TakeoffRequestEvent>([this](const TakeoffRequestEvent& event) {
        if (!this->commandManager) {
            std::cerr << "EventController: Takeoff request ignored, command manager not ready.\n";
            return;
        }
        std::cout << "EventController: Processing Takeoff Request Event to altitude " << event.altitude << "\n";

        // configManager henuz baglanmadiysa varsayilan (cok rotorlu) davranisa dus.
        const VehicleType vehicleType =
            this->configManager ? this->configManager->vehicle_type : VehicleType::QUADCOPTER;

        switch (vehicleType)
        {
        case VehicleType::FIXED_WING: {
            FixedWingTakeoffCommand fixedWingTakeoffCommand;
            fixedWingTakeoffCommand.execute(this->mavsdk, static_cast<float>(event.altitude));
            break;
        }
        case VehicleType::QUADCOPTER:
        default: {
            TakeoffCommand takeoffCommand;
            takeoffCommand.execute(this->mavsdk, static_cast<float>(event.altitude));
            break;
        }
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
        if (this->missionHandler) {
            this->missionHandler->initializeMissionPlugin();
        } else {
            std::cerr << "EventController: Mission handler not ready, plugins not initialized.\n";
        }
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

    bus.subscribe<FlightModeEvent>([this](const FlightModeEvent& event) {
        if (!this->gcsMessageHandler) {
            return;
        }
        this->gcsMessageHandler->updateTelemetry([&event](TelemetryData& telemetry) {
            telemetry.flight_mode = event.mode;
        });
    });

    bus.subscribe<BatteryEvent>([this](const BatteryEvent& event) {
        if (!this->gcsMessageHandler) {
            return;
        }
        this->gcsMessageHandler->updateTelemetry([&event](TelemetryData& telemetry) {
            telemetry.battery = event.remaining_percent;
        });
    });

    bus.subscribe<GpsInfoEvent>([this](const GpsInfoEvent& event) {
        if (!this->gcsMessageHandler) {
            return;
        }
        this->gcsMessageHandler->updateTelemetry([&event](TelemetryData& telemetry) {
            telemetry.num_satellites = event.num_satellites;
        });
    });

    bus.subscribe<RawGpsEvent>([this](const RawGpsEvent& event) {
        if (!this->gcsMessageHandler) {
            return;
        }
        this->gcsMessageHandler->updateTelemetry([&event](TelemetryData& telemetry) {
            telemetry.speed = event.velocity_m_s;
        });
    });

    bus.subscribe<HealthEvent>([this](const HealthEvent& event){
        if (!this->gcsMessageHandler) {
            return;
        }
        this->gcsMessageHandler->updateHealth([&event](HealthData& health) {
            health.is_gyrometer_calibration_ok = event.is_gyrometer_calibration_ok;
            health.is_accelerometer_calibration_ok = event.is_accelerometer_calibration_ok;
            health.is_magnetometer_calibration_ok = event.is_magnetometer_calibration_ok;
            health.is_local_position_ok = event.is_local_position_ok;
            health.is_global_position_ok = event.is_global_position_ok;
            health.is_home_position_ok = event.is_home_position_ok;
            health.is_armable = event.is_armable;
        });
    });

    bus.subscribe<AttitudeEvent>([this](const AttitudeEvent& event){
        if (!this->gcsMessageHandler) {
            return;
        }
        this->gcsMessageHandler->updateTelemetry([&event](TelemetryData& telemetry) {
            telemetry.yaw = event.yaw;
            telemetry.pitch = event.pitch;
            telemetry.roll = event.roll;
        });
    });

    bus.subscribe<VehicleTypeEvent>([this](const VehicleTypeEvent& event){
        if (!this->configManager) {
            std::cerr << "EventController: Vehicle type update ignored, config manager not ready.\n";
            return;
        }
        if(event.vehicle_type == "QUADROTOR") {
            this->configManager->vehicle_type = VehicleType::QUADCOPTER;
        } else if(event.vehicle_type == "FIXED_WING") {
            this->configManager->vehicle_type = VehicleType::FIXED_WING;
        } else if(event.vehicle_type == "VTOL") {
            this->configManager->vehicle_type = VehicleType::VTOL;
        } else {
            std::cerr << "EventController: Unknown vehicle type received: " << event.vehicle_type << "\n";
        }
    });

    bus.subscribe<Px4StatusEvent>([this](const Px4StatusEvent& ev) {
        if (!this->gcsConnectionManager) {
            return;
        }

        json j;
        j["type"]     = "px4_status";
        j["severity"] = ev.severity;
        j["text"]     = ev.text;

        std::cout << "EventController: Sending PX4 Status - Severity: " << ev.severity << ", Text: " << ev.text << "\n";

        this->gcsConnectionManager->sendData(j.dump() + "\n");
    });

    bus.subscribe<MissionUploadResultEvent>([this](const MissionUploadResultEvent& event) {
        if (!this->gcsConnectionManager) {
            return;
        }
        json j;
        j["type"]       = "mission_upload_result";
        j["mission_id"] = event.mission_id;
        j["success"]    = event.success;
        j["message"]    = event.message;
        this->gcsConnectionManager->sendData(j.dump() + "\n");
    });

    bus.subscribe<MissionStartResultEvent>([this](const MissionStartResultEvent& event) {
        if (!this->gcsConnectionManager) {
            return;
        }
        json j;
        j["type"]       = "mission_start_result";
        j["mission_id"] = event.mission_id;
        j["success"]    = event.success;
        j["message"]    = event.message;
        this->gcsConnectionManager->sendData(j.dump() + "\n");
    });

    bus.subscribe<PhotoCapturedEvent>([this](const PhotoCapturedEvent& event) {
        std::cout << "EventController: Photo captured: " << event.path << "\n";
        if (!this->gcsConnectionManager) {
            return;
        }
        json j;
        j["type"]           = "photo_captured";
        j["path"]           = event.path;
        j["waypoint_index"] = event.waypoint_index;
        j["mission_id"]     = event.mission_id;
        j["lat"]            = event.latitude;
        j["lon"]            = event.longitude;
        j["alt"]            = event.altitude;
        j["geotagged"]      = event.geotagged;
        this->gcsConnectionManager->sendData(j.dump() + "\n");
    });

    bus.subscribe<PhotoCaptureFailedEvent>([this](const PhotoCaptureFailedEvent& event) {
        std::cerr << "EventController: Photo capture failed: " << event.reason << "\n";
        if (!this->gcsConnectionManager) {
            return;
        }
        json j;
        j["type"]           = "photo_failed";
        j["waypoint_index"] = event.waypoint_index;
        j["mission_id"]     = event.mission_id;
        j["reason"]         = event.reason;
        this->gcsConnectionManager->sendData(j.dump() + "\n");
    });

    bus.subscribe<SetHomeRequestEvent>([this](const SetHomeRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Set Home Request Event\n";
            //SetHomeCommand setHomeCommand;
            //setHomeCommand.execute(this->mavsdk);
        }
    });

}

void EventController::onPositionEvent(const PositionEvent& event) {
    //std::cout << "EventController: Received Position Event - Latitude: " << event.latitude
    //          << ", Longitude: " << event.longitude
    //          << ", Altitude: " << event.altitude << "\n";
}
