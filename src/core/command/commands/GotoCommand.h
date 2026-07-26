#pragma once

#include "../ICommand.h"
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/plugins/action/action.hpp>
#include <cmath>
#include <iostream>
#include <limits>
#include <string>

// Araci belirtilen koordinata gonderir (MAV_CMD_DO_REPOSITION).
//
// DIKKAT: mavsdk::Action::goto_location irtifayi AMSL (deniz seviyesinden)
// bekler. Buraya gelen irtifa cevrilmis olmali; goreli irtifayi dogrudan
// gecirmek aracin yere dogru dalmasina yol acar.
//
// PX4'te MAVSDK once ucus modunu Hold'a alir, sonra komutu gonderir. Bu yuzden
// arac havada ve kontrol edilebilir durumda degilse komut reddedilir.
class GotoCommand : public ICommand {
public:
    void execute(mavsdk::Mavsdk& mavsdk) override {
        std::cerr << "GotoCommand: target required, ignoring parameterless execute().\n";
    }

    // yaw_deg NaN ise arac mevcut yonunu korur (MAVLink: param4 = NaN).
    bool execute(mavsdk::Mavsdk& mavsdk, double latitude_deg, double longitude_deg,
                 float absolute_altitude_m, float yaw_deg, std::string& message) {
        auto systems = mavsdk.systems();
        if (systems.empty() || systems.front() == nullptr) {
            message = "no system connected";
            std::cerr << "GotoCommand: No system connected!\n";
            return false;
        }

        mavsdk::Action action{systems.front()};

        std::cout << "GotoCommand: Going to " << latitude_deg << ", " << longitude_deg
                  << " at " << absolute_altitude_m << " m AMSL";
        if (std::isnan(yaw_deg)) {
            std::cout << " (yaw unchanged)\n";
        } else {
            std::cout << " (yaw " << yaw_deg << " deg)\n";
        }

        const auto result =
            action.goto_location(latitude_deg, longitude_deg, absolute_altitude_m, yaw_deg);
        message = actionResultToString(result);

        if (result != mavsdk::Action::Result::Success) {
            std::cerr << "GotoCommand: goto failed: " << message << "\n";
            return false;
        }
        std::cout << "GotoCommand: Goto command sent successfully!\n";
        return true;
    }

    CommandType getType() const override {
        return CommandType::GOTO;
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
