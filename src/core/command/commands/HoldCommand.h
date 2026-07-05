#pragma once

#include "../ICommand.h"
#include <mavsdk/mavsdk.h>
#include <mavsdk/plugins/action/action.h>
#include <iostream>

class HoldCommand : public ICommand {
public:
    void execute(mavsdk::Mavsdk& mavsdk) override {
        auto systems = mavsdk.systems();
        if (systems.empty()) {
            std::cerr << "HoldCommand: No system connected!\n";
            return;
        }
        auto system = systems.front();
        mavsdk::Action action{system};
        std::cout << "Hold (loiter)...\n";
        auto hold_result = action.hold();
        if (hold_result != mavsdk::Action::Result::Success) {
            std::cerr << "Hold failed: " << actionResultToString(hold_result) << "\n";
            return;
        }
        std::cout << "Hold command sent successfully!\n";
    }

    CommandType getType() const override {
        return CommandType::HOLD;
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