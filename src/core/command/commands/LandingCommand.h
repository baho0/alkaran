#pragma once

#include "../ICommand.h"
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/plugins/action/action.hpp>
#include <iostream>
#include <thread>
#include <chrono>

class LandingCommand : public ICommand {
public:
    void execute(mavsdk::Mavsdk& mavsdk) override {
        auto systems = mavsdk.systems();
        if (systems.empty()) {
            std::cerr << "LandingCommand: No system connected!\n";
            return;
        }

        auto system = systems.front();

        mavsdk::Action action{system};

        std::cout << "Landing...\n";
        auto landing_result = action.land();
        if (landing_result != mavsdk::Action::Result::Success) {
            std::cerr << "Landing failed: " << actionResultToString(landing_result) << "\n";
            return;
        }

        std::cout << "Landing command sent successfully!\n";
    }

    CommandType getType() const override {
        return CommandType::LANDING;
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
