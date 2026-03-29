#pragma once

#include "../ICommand.h"
#include <mavsdk/mavsdk.h>
#include <mavsdk/plugins/action/action.h>
#include <iostream>
#include <cmath>

class GoToCommand : public ICommand {
public:
    void execute(mavsdk::Mavsdk& mavsdk) override {
        std::cerr << "GoToCommand: lat/lon/alt parametresi gerekli!\n";
    }

    void execute(mavsdk::Mavsdk& mavsdk, double lat, double lon, float alt_amsl, float yaw_deg = NAN) {
        auto systems = mavsdk.systems();
        if (systems.empty()) {
            std::cerr << "GoToCommand: Sistem bagli degil!\n";
            return;
        }
        auto system = systems.front();
        mavsdk::Action action{system};

        std::cout << "GoToCommand: goto_location -> lat=" << lat
                  << " lon=" << lon << " alt=" << alt_amsl << "m (AMSL)\n";

        auto result = action.goto_location(lat, lon, alt_amsl, yaw_deg);

        if (result != mavsdk::Action::Result::Success) {
            std::cerr << "GoToCommand: Basarisiz - " << result << "\n";
        } else {
            std::cout << "GoToCommand: Komut basariyla gonderildi.\n";
        }
    }

    CommandType getType() const override {
        return CommandType::GOTO;
    }
};