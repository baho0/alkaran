#pragma once

#include "../ICommand.h"
#include <mavsdk/mavsdk.h>
#include <mavsdk/plugins/action/action.h>
#include <mavsdk/plugins/mission/mission.h>
#include <iostream>
#include <cmath>
#include <thread>
#include <chrono>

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
        mavsdk::Action  action{system};
        mavsdk::Mission mission{system};

        std::cout << "GoToCommand: Mevcut mission durduruluyor...\n";

        auto pause_result = mission.pause_mission();
        if (pause_result != mavsdk::Mission::Result::Success) {
            std::cout << "GoToCommand: pause_mission sonucu: " << pause_result
                      << " (mission aktif olmayabilir, devam ediliyor)\n";
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(300));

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