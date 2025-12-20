#pragma once

#include "MavMission.h"
#include <unordered_map>
#include <string>
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include <mavsdk/mavsdk.h>
#include <mavsdk/plugins/mission/mission.h>
#include <memory>

class MissionHandler {
public:
    MissionHandler(mavsdk::Mavsdk& mavsdk, EventBus& bus) : mavsdk(mavsdk), bus(bus) {}
    ~MissionHandler() = default;
    MavMission& getMission(const std::string& missionId) {
        return missions[missionId];
    }
    void deleteMission(const std::string& missionId) {
        missions.erase(missionId);
    }
    void addMission(const std::string& missionId, const MavMission& mission) {
        missions[missionId] = mission;
    }

    void startMission(const std::string& missionId) {
        if (!mission) {
            std::cerr << "MissionHandler: Mission plugin not initialized!\n";
            return;
        }
        std::cout << "MissionHandler: Starting mission '" << missionId << "'\n";
        //mission->start_mission();
        mavsdk::Action action{mavsdk.systems().at(0)};
        action.arm();
        mission->start_mission_async([this](mavsdk::Mission::Result result) {
            if (result == mavsdk::Mission::Result::Success) {
                std::cout << "MissionHandler: Mission started successfully!\n";
            } else {
                std::cerr << "MissionHandler: Mission start failed: " << result << "\n";
            }
        });
    }

    void uploadMission(const std::string& missionId) {
        if (!mission) {
            std::cerr << "MissionHandler: Mission plugin not initialized!\n";
            return;
        }
        
        if (missions.find(missionId) == missions.end()) {
            std::cerr << "MissionHandler: Mission '" << missionId << "' not found!\n";
            return;
        }

        for(auto mission : missions){
            std::cout << "MissionHandler: Mission '" << mission.first << "' has " << mission.second.getMissionItems().size() << " waypoints.\n";
        }
        
        std::cout << "MissionHandler: Uploading mission '" << missionId << "'\n";
        currentMissionPlan = convertToMissionPlan(missions[missionId]);
        
        auto result = mission->upload_mission(currentMissionPlan);
        if (result == mavsdk::Mission::Result::Success) {
            std::cout << "MissionHandler: Mission uploaded successfully!\n";
        } else {
            std::cerr << "MissionHandler: Mission upload failed: " << result << "\n";
        }
    }
    void initializeMissionPlugin() {
        if (!mavsdk.systems().empty()) {
            mission = std::make_unique<mavsdk::Mission>(mavsdk.systems().at(0));
        }
    }


private:
    std::unordered_map<std::string, MavMission> missions;
    EventBus& bus;
    mavsdk::Mission::MissionPlan convertToMissionPlan(MavMission& mission) {
        mavsdk::Mission::MissionPlan plan;
        for (auto waypoint : mission.getMissionItems()) {
            plan.mission_items.push_back(waypoint.missionItem);
        }
        return plan;
    }
    mavsdk::Mission::MissionPlan currentMissionPlan;
    mavsdk::Mavsdk& mavsdk;
    std::unique_ptr<mavsdk::Mission> mission;
};