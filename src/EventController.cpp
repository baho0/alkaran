#include "EventController.h"
#include "core/connection/ConnectionManager.h"
#include "core/eventbus/EventBus.h"
#include "core/eventbus/Events.h"
#include "core/competition/CompetitionLoop.h"
#include <mavsdk/plugins/mavlink_passthrough/mavlink_passthrough.h>

using nlohmann::json;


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
            switch (this->configManager->vehicle_type)
            {
            case VehicleType::QUADCOPTER: {
                TakeoffCommand takeoffCommand;
                takeoffCommand.execute(this->mavsdk, static_cast<float>(event.altitude));
                break;
            }
            case VehicleType::FIXED_WING: {
                FixedWingTakeoffCommand fixedWingTakeoffCommand;
                fixedWingTakeoffCommand.execute(this->mavsdk, static_cast<float>(event.altitude));
                break;
            }
            default:
                TakeoffCommand takeoffCommand;
                takeoffCommand.execute(this->mavsdk, static_cast<float>(event.altitude));
                break;
            }
        }
    });

    bus.subscribe<ArmRequestEvent>([this](const ArmRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Arm Request Event\n";
            // Ayrı thread'de çalıştır — ArmingCommand health_all_ok bekliyor, EventBus'ı bloklamamalı
            std::thread([this]() {
                ArmingCommand armingCommand;
                armingCommand.execute(this->mavsdk);
            }).detach();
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

    bus.subscribe<HoldRequestEvent>([this](const HoldRequestEvent& event) {
        if (this->commandManager) {
            std::cout << "EventController: Processing Hold Request Event\n";
            HoldCommand holdCommand;
            holdCommand.execute(this->mavsdk);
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
        this->gcsMessageHandler->getTelemetryData()->flight_mode = event.mode;
        this->gcsMessageHandler->updateMessage();
    });

    bus.subscribe<BatteryEvent>([this](const BatteryEvent& event) {
        this->gcsMessageHandler->getTelemetryData()->battery = event.remaining_percent;
        this->gcsMessageHandler->updateMessage();
    });

    bus.subscribe<GpsInfoEvent>([this](const GpsInfoEvent& event) {
        this->gcsMessageHandler->getTelemetryData()->num_satellites = event.num_satellites;
        this->gcsMessageHandler->updateMessage();
    });

    bus.subscribe<RawGpsEvent>([this](const RawGpsEvent& event) {
        this->gcsMessageHandler->getTelemetryData()->speed = event.velocity_m_s;
        this->gcsMessageHandler->updateMessage();
    });

    bus.subscribe<HealthEvent>([this](const HealthEvent& event){
        this->gcsMessageHandler->getHealthData()->is_gyrometer_calibration_ok = event.is_gyrometer_calibration_ok;
        this->gcsMessageHandler->getHealthData()->is_accelerometer_calibration_ok = event.is_accelerometer_calibration_ok;
        this->gcsMessageHandler->getHealthData()->is_magnetometer_calibration_ok = event.is_magnetometer_calibration_ok;
        this->gcsMessageHandler->getHealthData()->is_level_calibration_ok = event.is_level_calibration_ok;
        this->gcsMessageHandler->getHealthData()->is_local_position_ok = event.is_local_position_ok;
        this->gcsMessageHandler->getHealthData()->is_global_position_ok = event.is_global_position_ok;
        this->gcsMessageHandler->getHealthData()->is_home_position_ok = event.is_home_position_ok;
        this->gcsMessageHandler->updateMessage();
    });    

    bus.subscribe<AttitudeEvent>([this](const AttitudeEvent& event){
        this->gcsMessageHandler->getTelemetryData()->yaw = event.yaw;
        this->gcsMessageHandler->getTelemetryData()->pitch = event.pitch;
        this->gcsMessageHandler->getTelemetryData()->roll = event.roll;
        this->gcsMessageHandler->updateMessage();
    });

    bus.subscribe<VehicleTypeEvent>([this](const VehicleTypeEvent& event){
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

    bus.subscribe<SetHomeRequestEvent>([this](const SetHomeRequestEvent& event) {
        std::cout << "EventController: Processing Set Home Request Event\n";
        auto systems = this->mavsdk.systems();
        if (systems.empty()) {
            std::cerr << "EventController: SetHome failed — no system connected\n";
            return;
        }
        auto system = systems.front();
        mavsdk::MavlinkPassthrough mavlink_passthrough{system};

        mavsdk::MavlinkPassthrough::CommandLong cmd{};
        cmd.target_sysid = system->get_system_id();
        cmd.target_compid = MAV_COMP_ID_AUTOPILOT1;
        cmd.command = MAV_CMD_DO_SET_HOME;
        cmd.param1 = event.use_current ? 1.0f : 0.0f;
        cmd.param2 = 0;
        cmd.param3 = 0;
        cmd.param4 = 0;
        cmd.param5 = event.use_current ? 0 : static_cast<float>(event.lat);
        cmd.param6 = event.use_current ? 0 : static_cast<float>(event.lon);
        cmd.param7 = event.use_current ? 0 : static_cast<float>(event.alt);

        if (event.use_current) {
            std::cout << "EventController: Setting home to CURRENT position\n";
        } else {
            std::cout << "EventController: Setting home to lat=" << event.lat
                      << " lon=" << event.lon << " alt=" << event.alt << "\n";
        }

        auto result = mavlink_passthrough.send_command_long(cmd);
        if (result != mavsdk::MavlinkPassthrough::Result::Success) {
            std::cerr << "EventController: SetHome command failed\n";
        } else {
            std::cout << "EventController: SetHome command sent successfully\n";
        }
    });

    bus.subscribe<GoToRequestEvent>([this](const GoToRequestEvent& event) {
        std::cout << "EventController: Processing GoTo Request -> lat=" << event.lat
                  << " lon=" << event.lon << " alt=" << event.alt << "\n";
        GoToCommand goToCommand;
        goToCommand.execute(this->mavsdk, event.lat, event.lon,
                            static_cast<float>(event.alt), NAN);
    });

    // ─────────────────────────────────────────────────────────────────────
    // KAMIKAZE DIK DALIS — Offboard set_attitude handler'lari (← EKLENDI)
    // ─────────────────────────────────────────────────────────────────────
    // KamikazeMission bunlari yayinlar; biz MAVSDK Offboard'a ceviririz.
    // GoTo ile ayni desen. PX4 fixed-wing'de Offboard position desteklenmez
    // ama set_attitude DESTEKLENIR (dik dalis bununla yapilir).
    bus.subscribe<OffboardStartEvent>([this](const OffboardStartEvent&) {
        if (!offboard_) {
            if (this->mavsdk.systems().empty()) {
                std::cerr << "EventController: Offboard — sistem yok\n";
                return;
            }
            offboard_ = std::make_shared<mavsdk::Offboard>(this->mavsdk.systems().front());
        }
        // Offboard'i baslatmadan once bir setpoint vermek SART (yoksa reddedilir).
        mavsdk::Offboard::Attitude att{};
        att.roll_deg = 0; att.pitch_deg = 0; att.yaw_deg = 0; att.thrust_value = 0.3f;
        offboard_->set_attitude(att);
        auto r = offboard_->start();
        std::cout << "EventController: Offboard start -> " << r << "\n";
    });

    bus.subscribe<OffboardStopEvent>([this](const OffboardStopEvent&) {
        if (offboard_ && offboard_->is_active()) {
            auto r = offboard_->stop();   // PX4 Hold moduna gecer
            std::cout << "EventController: Offboard stop -> " << r << "\n";
        }
    });

    bus.subscribe<DiveAttitudeEvent>([this](const DiveAttitudeEvent& e) {
        if (!offboard_) return;
        mavsdk::Offboard::Attitude att{};
        att.roll_deg     = e.roll_deg;
        att.pitch_deg    = e.pitch_deg;
        att.yaw_deg      = e.yaw_deg;
        att.thrust_value = e.throttle;
        offboard_->set_attitude(att);
        // NOT: log basma — 10Hz'de spam olur.
    });

    // GCS "Go & Continue Mission" → kullanıcı haritadan bir WP'ye basar; uçak
    // o WP'ye gidip mission'ı o item'dan itibaren devam ettirmelidir.
    //
    // İki ayrı sorunu birden çözüyoruz:
    //
    // 1) PX4 mode geçişi: MAV_CMD_DO_SET_MODE komutu PX4'te resmi olarak
    //    "deprecated" — bazı sürümlerde fixed-wing HOLD'dan AUTO/MISSION'a
    //    geçişi reddediyor. PX4 ve QGC'nin standart yöntemi SET_MODE *MAVLink
    //    mesajı* (msgid 11) göndermek (komut değil). MissionRaw::start_mission
    //    PX4'e MAV_CMD_MISSION_START gönderir ama bu komut da "şu anki mode
    //    Mission değilse moda geç" zorlaması yapmaz. Bu yüzden mode'u açıkça
    //    SET_MODE mesajı ile ayarlıyoruz.
    //
    // 2) Off-by-N indeks: GCS'nin gönderdiği wp_index, raw mission upload'taki
    //    seq ile birebir eşleşmiyor. mainwindow.cpp::sendRawMissionFromTableToFC
    //    payload'ın başına NAV_TAKEOFF + DO_CHANGE_SPEED, sonuna LOITER_TO_ALT
    //    + LAND ekliyor. Yani UI'daki marker idx=0 → PX4 seq=2. GCS bunu
    //    bilmiyor olabileceği için lat/lon'u da gönderiyor; biz raw mission
    //    içinde en yakın navigasyon item'ını bulup gerçek seq'i kullanıyoruz.
    //    lat/lon yoksa idx fallback.
    bus.subscribe<JumpToMissionItemEvent>([this](const JumpToMissionItemEvent& event) {
        std::cout << "EventController: Processing JumpToMissionItem -> mid='"
                  << event.mission_id << "' idx=" << event.item_index
                  << " hint=(" << event.lat << "," << event.lon << ")\n";

        if (!this->missionHandler) {
            std::cerr << "EventController: missionHandler NULL — JumpToMissionItem yok sayildi.\n";
            return;
        }

        std::string mid = event.mission_id;
        if (mid.empty()) {
            mid = this->missionHandler->getAnyMissionId();
            if (mid.empty()) {
                std::cerr << "EventController: JumpToMissionItem icin yuklu mission yok.\n";
                return;
            }
            std::cout << "EventController: mission_id bostu, fallback='" << mid << "'\n";
        }

        // ---- (a) lat/lon → gerçek raw mission seq ----
        int realSeq = -1;
        if (event.lat != 0.0 && event.lon != 0.0) {
            realSeq = this->missionHandler->findRawSeqByLatLon(mid, event.lat, event.lon);
        }
        if (realSeq < 0) {
            // Koordinat ipucu yok ya da eşleşme yok → GCS idx'ini kullan.
            // (Eski/standart Mission planı için zaten doğru olabilir.)
            realSeq = event.item_index;
            std::cout << "EventController: realSeq bulunamadi, GCS idx kullaniliyor: "
                      << realSeq << "\n";
        } else if (realSeq != event.item_index) {
            std::cout << "EventController: GCS idx=" << event.item_index
                      << " → gercek raw seq=" << realSeq
                      << " (off-by-" << (realSeq - event.item_index)
                      << " duzeltildi).\n";
        }

        // ---- (b) PX4'ü AUTO/MISSION moduna al — SET_MODE *MAVLink mesajı* ----
        // PX4 custom_mode bit-packing:
        //   custom_main_mode = 4 (AUTO)        → byte 2
        //   custom_sub_mode  = 4 (AUTO_MISSION) → byte 3
        // custom_mode = (sub_mode << 24) | (main_mode << 16) = 0x04040000
        auto systems = this->mavsdk.systems();
        if (systems.empty()) {
            std::cerr << "EventController: JumpToMissionItem — sistem bagli degil!\n";
            return;
        }
        auto system = systems.front();
        mavsdk::MavlinkPassthrough mavlink_passthrough{system};

        const uint8_t  base_mode   = MAV_MODE_FLAG_CUSTOM_MODE_ENABLED; // 1
        const uint32_t custom_mode =
            (static_cast<uint32_t>(4) << 24) |  // sub  = AUTO_MISSION
            (static_cast<uint32_t>(4) << 16);   // main = AUTO

        const uint8_t target_sysid = system->get_system_id();

        auto qres = mavlink_passthrough.queue_message(
            [target_sysid, base_mode, custom_mode]
            (auto mavlink_address, uint8_t channel) {
                mavlink_message_t msg;
                mavlink_msg_set_mode_pack_chan(
                    mavlink_address.system_id,
                    mavlink_address.component_id,
                    channel,
                    &msg,
                    target_sysid,
                    base_mode,
                    custom_mode);
                return msg;
            });
        if (qres != mavsdk::MavlinkPassthrough::Result::Success) {
            std::cerr << "EventController: SET_MODE mesaji gonderilemedi.\n";
        } else {
            std::cout << "EventController: SET_MODE -> AUTO/MISSION (custom_mode=0x"
                      << std::hex << custom_mode << std::dec << ") gonderildi.\n";
        }

        // ---- (c) Hedef item'a atla + mission'ı (yeniden) başlat ----
        // PX4 modu Mission'a geçtiyse vehicle bu item'dan itibaren uçar.
        this->missionHandler->setCurrentItem(mid, realSeq);
    });

    bus.subscribe<CompetitionStartEvent>([this](const CompetitionStartEvent&) {
        if (this->competitionLoop) {
            std::cout << "EventController: Yarışma başlatılıyor!\n";
            this->competitionLoop->start();
        }
    });
    bus.subscribe<CompetitionStopEvent>([this](const CompetitionStopEvent&) {
        if (this->competitionLoop) {
            std::cout << "EventController: Yarışma durduruluyor.\n";
            this->competitionLoop->stop();
        }
    });

}

void EventController::onPositionEvent(const PositionEvent& event) {
    //std::cout << "EventController: Received Position Event - Latitude: " << event.latitude
    //          << ", Longitude: " << event.longitude
    //          << ", Altitude: " << event.altitude << "\n";
}