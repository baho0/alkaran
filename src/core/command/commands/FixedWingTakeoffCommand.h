#pragma once

#include "../ICommand.h"
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/plugins/action/action.hpp>
#include <iostream>
#include <thread>
#include <chrono>

class FixedWingTakeoffCommand : public ICommand {
public:

    void execute(mavsdk::Mavsdk& mavsdk) override {
        execute(mavsdk, 2.5);
    }

    void execute(mavsdk::Mavsdk& mavsdk, float altitude = 2.5) {
        auto systems = mavsdk.systems();
        if (systems.empty()) {
            std::cerr << "TakeoffCommand: No system connected!\n";
            return;
        }

        auto system = systems.front();

        mavsdk::Action action{system};

        float desired_altitude = altitude;
        auto alt_result = action.set_takeoff_altitude(desired_altitude);
        if (alt_result != mavsdk::Action::Result::Success) {
            std::cerr << "Failed to set takeoff altitude: "
                    << actionResultToString(alt_result) << "\n";
            return;
        }

        std::cout << "Taking off to " << desired_altitude << "m ...\n";
        auto takeoff_result = action.takeoff();
        if (takeoff_result != mavsdk::Action::Result::Success) {
            std::cerr << "Takeoff failed: " << actionResultToString(takeoff_result) << "\n";
            return;
        }


        std::cout << "Takeoff command sent successfully!\n";
    }

    CommandType getType() const override {
        return CommandType::TAKEOFF;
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
