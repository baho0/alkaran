#pragma once

#include "../ICommand.h"
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/plugins/action/action.hpp>
#include <iostream>
#include <string>
#include <thread>
#include <chrono>

class LandingCommand : public ICommand {
public:
    void execute(mavsdk::Mavsdk& mavsdk) override {
        std::string message;
        execute(mavsdk, message);
    }

    bool execute(mavsdk::Mavsdk& mavsdk, std::string& message) {
        auto systems = mavsdk.systems();
        if (systems.empty() || systems.front() == nullptr) {
            message = "no system connected";
            std::cerr << "LandingCommand: No system connected!\n";
            return false;
        }

        mavsdk::Action action{systems.front()};

        std::cout << "Landing...\n";
        const auto result = action.land();
        message = actionResultToString(result);
        if (result != mavsdk::Action::Result::Success) {
            std::cerr << "Landing failed: " << message << "\n";
            return false;
        }

        std::cout << "Landing command sent successfully!\n";
        return true;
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
