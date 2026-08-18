#pragma once
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/system.hpp>
#include <mavsdk/plugins/telemetry/telemetry.hpp>
#include <iostream>
#include <iomanip>
#include <memory>
#include <thread>
#include <chrono>
#include <atomic>
#include <exception>
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"

class TelemetryManager {
public:
    TelemetryManager(mavsdk::Mavsdk& mavsdk, EventBus& bus) : mavsdk(mavsdk), bus(bus) {

    }

    ~TelemetryManager() = default;

    void startTelemetry() {

        while(listenTelemetry){
            // systems() her cagrida yeni bir kopya dondurur; empty() ile at(0)
            // arasinda liste degisirse at(0) std::out_of_range atardi.
            auto systems = mavsdk.systems();
            if(isSubscribed || systems.empty() || systems.front() == nullptr){
                // Bosuna donup CPU yakmamak icin bekle (Pi uzerinde onemli).
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }

            try {
                this->telemetry = std::make_unique<mavsdk::Telemetry>(systems.front());
                telemetry->subscribe_position([this](mavsdk::Telemetry::Position position) {
                    // Iki irtifa da tasiniyor: disari (GCS, fotograf EXIF) goreli
                    // irtifa verilir; AMSL ise "goto" komutunun goreli irtifayi
                    // AMSL'e cevirmesi icin gereken (AMSL - goreli) referansidir.
                    bus.publish(PositionEvent{
                        position.latitude_deg,
                        position.longitude_deg,
                        position.absolute_altitude_m,
                        position.relative_altitude_m
                    });
                });
                telemetry->subscribe_battery([this](mavsdk::Telemetry::Battery battery) {
                    bus.publish(BatteryEvent{
                        battery.remaining_percent,
                        battery.voltage_v
                    });
                });
                telemetry->subscribe_flight_mode([this](mavsdk::Telemetry::FlightMode mode) {
                    std::string mode_str = "UNKNOWN";
                    switch (mode)
                    {
                    case mavsdk::Telemetry::FlightMode::Hold:
                        mode_str = "Hold";
                        break;
                    case mavsdk::Telemetry::FlightMode::Takeoff:
                        mode_str = "Takeoff";
                        break;
                    case mavsdk::Telemetry::FlightMode::Land:
                        mode_str = "Land";
                        break;
                    case mavsdk::Telemetry::FlightMode::ReturnToLaunch:
                        mode_str = "ReturnToLaunch";
                        break;
                    case mavsdk::Telemetry::FlightMode::Mission:
                        mode_str = "Mission";
                        break;
                    case mavsdk::Telemetry::FlightMode::Offboard:
                        mode_str = "Offboard";
                        break;
                    case mavsdk::Telemetry::FlightMode::Manual:
                        mode_str = "Manual";
                        break;
                    default:
                        mode_str = "UNKNOWN";
                        break;
                    }
                    bus.publish(FlightModeEvent{
                        mode_str
                    });

                });
                telemetry->subscribe_health([this](mavsdk::Telemetry::Health health) {
                    // Alan alan atama: sirali aggregate init'te bir alan kayarsa
                    // yanlis health bilgisi GCS'e gider ve derleyici uyarmaz.
                    HealthEvent ev;
                    ev.is_gyrometer_calibration_ok = health.is_gyrometer_calibration_ok;
                    ev.is_accelerometer_calibration_ok = health.is_accelerometer_calibration_ok;
                    ev.is_magnetometer_calibration_ok = health.is_magnetometer_calibration_ok;
                    ev.is_local_position_ok = health.is_local_position_ok;
                    ev.is_global_position_ok = health.is_global_position_ok;
                    ev.is_home_position_ok = health.is_home_position_ok;
                    ev.is_armable = health.is_armable;
                    bus.publish(ev);
                });
                telemetry->subscribe_attitude_euler([this](mavsdk::Telemetry::EulerAngle euler) {
                    bus.publish(AttitudeEvent{
                        euler.yaw_deg,
                        euler.pitch_deg,
                        euler.roll_deg
                    });
                });
                telemetry->subscribe_gps_info([this](mavsdk::Telemetry::GpsInfo gps_info) {
                    bus.publish(GpsInfoEvent{
                        gps_info.num_satellites
                    });
                });

                telemetry->subscribe_raw_gps([this](mavsdk::Telemetry::RawGps raw_gps) {
                    bus.publish(RawGpsEvent{
                        raw_gps.velocity_m_s
                    });

                });
                telemetry->subscribe_status_text(
                    [this](const mavsdk::Telemetry::StatusText& st)
                {
                    Px4StatusEvent ev;
                    using S = mavsdk::Telemetry::StatusTextType;
                    switch (st.type) {
                    case S::Debug:      ev.severity = "DEBUG";      break;
                    case S::Info:       ev.severity = "INFO";       break;
                    case S::Warning:    ev.severity = "WARNING";    break;
                    case S::Error:      ev.severity = "ERROR";      break;
                    case S::Critical:   ev.severity = "CRITICAL";   break;
                    case S::Alert:      ev.severity = "ALERT";      break;
                    case S::Emergency:  ev.severity = "EMERGENCY";  break;
                    default:            ev.severity = "UNKNOWN";    break;
                    }

                    ev.text = st.text; 
                    bus.publish(ev);

                });
                isSubscribed = true;
                std::cout << "TelemetryManager: Telemetry subscriptions established.\n";
            } catch (const std::exception& e) {
                std::cerr << "TelemetryManager: Failed to set up telemetry: " << e.what()
                          << ". Retrying in 1s.\n";
                this->telemetry.reset();
                isSubscribed = false;
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        }
    }

    void setListenTelemetry(bool listen) {
        listenTelemetry = listen;
    }

    void stopTelemetry() {
        listenTelemetry = false;
    }
private:
    // Baska bir thread'den stopTelemetry() cagrilabildigi icin atomic.
    std::atomic<bool> listenTelemetry{true};
    std::atomic<bool> isSubscribed{false};
    mavsdk::Mavsdk& mavsdk;
    std::unique_ptr<mavsdk::Telemetry> telemetry;
    EventBus& bus;
};