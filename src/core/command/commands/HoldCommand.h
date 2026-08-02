#pragma once

#include "../ICommand.h"
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/plugins/action/action.hpp>
#include <iostream>
#include <string>

// Araci Hold (PX4) / Loiter (ArduPilot) ucus moduna alir: mevcut konumda
// bekler. Devam eden bir gorevi veya goto hedefini de keser, bu yuzden GCS
// tarafinda "dur/bekle" butonunun karsiligidir.
class HoldCommand : public ICommand {
public:
    void execute(mavsdk::Mavsdk& mavsdk) override {
        std::string message;
        execute(mavsdk, message);
    }

    bool execute(mavsdk::Mavsdk& mavsdk, std::string& message) {
        auto systems = mavsdk.systems();
        if (systems.empty() || systems.front() == nullptr) {
            message = "no system connected";
            std::cerr << "HoldCommand: No system connected!\n";
            return false;
        }

        mavsdk::Action action{systems.front()};

        std::cout << "HoldCommand: Switching to Hold (Loiter) mode...\n";
        const auto result = action.hold();
        message = actionResultToString(result);

        if (result != mavsdk::Action::Result::Success) {
            std::cerr << "HoldCommand: Hold failed: " << message << "\n";
            return false;
        }
        std::cout << "HoldCommand: Hold command sent successfully!\n";
        return true;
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
            case Result::CommandDeniedLandedStateUnknown: return "Command denied, landed state unknown";
            case Result::CommandDeniedNotLanded: return "Command denied, not landed";
            case Result::Timeout: return "Timeout";
            case Result::Unsupported: return "Unsupported";
            case Result::Failed: return "Failed";
            case Result::Unknown: return "Unknown";
            default: return "Other";
        }
    }
};
