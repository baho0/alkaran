#pragma once

#include "../ICommand.h"
#include <mavsdk/mavsdk.h>
#include <mavsdk/plugins/action/action.h>
#include <mavsdk/plugins/telemetry/telemetry.h>
#include <iostream>
#include <thread>
#include <chrono>

class ArmingCommand : public ICommand {
public:
    void execute(mavsdk::Mavsdk& mavsdk) override {
        auto systems = mavsdk.systems();
        if (systems.empty()) {
            std::cerr << "ArmingCommand: No system connected!\n";
            return;
        }

        auto system = systems.front();

        mavsdk::Telemetry telemetry{system};
        mavsdk::Action action{system};

        // PX4 health check'lerinin geçmesini bekle (max 15 saniye)
        const int max_wait_s = 15;
        int waited = 0;
        while (!telemetry.health_all_ok() && waited < max_wait_s) {
            if (waited == 0) {
                std::cout << "ArmingCommand: Waiting for system to be ready...\n";
            }
            auto h = telemetry.health();
            if (waited % 3 == 0) {
                std::cout << "  health: gyro=" << h.is_gyrometer_calibration_ok
                          << " accel=" << h.is_accelerometer_calibration_ok
                          << " mag=" << h.is_magnetometer_calibration_ok
                          << " local=" << h.is_local_position_ok
                          << " global=" << h.is_global_position_ok
                          << " home=" << h.is_home_position_ok
                          << " armable=" << h.is_armable << "\n";
            }
            std::this_thread::sleep_for(std::chrono::seconds(1));
            waited++;
        }

        if (!telemetry.health_all_ok()) {
            std::cerr << "ArmingCommand: System not ready after " << max_wait_s
                      << "s, attempting arm anyway...\n";
        } else {
            std::cout << "ArmingCommand: System ready, health_all_ok = true\n";
        }

        std::cout << "Arming...\n";
        auto arm_result = action.arm();
        if (arm_result != mavsdk::Action::Result::Success) {
            std::cerr << "Arming failed: " << actionResultToString(arm_result) << "\n";
            return;
        }

        std::cout << "Arming command sent successfully!\n";
    }

    CommandType getType() const override {
        return CommandType::ARMING;
    }

    static std::string actionResultToString(mavsdk::Action::Result result) {
    using Result = mavsdk::Action::Result;
        switch (result) {
            case Result::Success: return "Success";
            case Result::NoSystem: return "No system";
            case Result::ConnectionError: return "Connection error";
            case Result::Busy: return "Busy";
            case Result::CommandDenied: return "Command denied";
            case Result::Timeout: return "Timeout";
            case Result::Unknown: return "Unknown";
            default: return "Other";
        }
    }
};