#pragma once

#include "../ICommand.h"
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/plugins/action/action.hpp>
#include <iostream>

class RtlCommand : public ICommand {
public:
    void execute(mavsdk::Mavsdk& mavsdk) override {
        auto systems = mavsdk.systems();
        if (systems.empty()) {
            std::cerr << "RtlCommand: No system connected!\n";
            return;
        }
        auto system = systems.front();
        mavsdk::Action action{system};
        std::cout << "Returning to Launch (RTL)...\n";
        auto rtl_result = action.return_to_launch();
        if (rtl_result != mavsdk::Action::Result::Success) {
            std::cerr << "RTL failed: " << actionResultToString(rtl_result) << "\n";
            return;
        }
        std::cout << "RTL command sent successfully!\n";
    }
    CommandType getType() const override {
        return CommandType::RTL;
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