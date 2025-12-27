#pragma once

#include "MavMission.h"
#include "IMission.h"
#include <unordered_map>
#include <string>
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include <mavsdk/mavsdk.h>
#include <mavsdk/plugins/mission/mission.h>
#include <mavsdk/plugins/mission_raw/mission_raw.h>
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
        if (missions.find(missionId) == missions.end()) {
            std::cerr << "MissionHandler: Mission '" << missionId << "' not found!\n";
            return;
        }
        
        std::cout << "MissionHandler: Starting mission '" << missionId << "'\n";
        mavsdk::Action action{mavsdk.systems().at(0)};
        action.arm();
        
        // Check if this is a raw mission
        bool isRawMission = !missions[missionId].getMissionItems().empty() && 
                           missions[missionId].getMissionItems()[0].type == MissionType::MAV_RAW_MISSION;
        
        if (isRawMission) {
            if (!missionRaw) {
                std::cerr << "MissionHandler: MissionRaw plugin not initialized!\n";
                return;
            }
            missionRaw->start_mission_async([this](mavsdk::MissionRaw::Result result) {
                if (result == mavsdk::MissionRaw::Result::Success) {
                    std::cout << "MissionHandler: Raw mission started successfully!\n";
                } else {
                    std::cerr << "MissionHandler: Raw mission start failed: " << result << "\n";
                }
            });
        } else {
            if (!mission) {
                std::cerr << "MissionHandler: Mission plugin not initialized!\n";
                return;
            }
            mission->start_mission_async([this](mavsdk::Mission::Result result) {
                if (result == mavsdk::Mission::Result::Success) {
                    std::cout << "MissionHandler: Mission started successfully!\n";
                } else {
                    std::cerr << "MissionHandler: Mission start failed: " << result << "\n";
                }
            });
        }
    }

    void uploadMission(const std::string& missionId) {
        if (missions.find(missionId) == missions.end()) {
            std::cerr << "MissionHandler: Mission '" << missionId << "' not found!\n";
            return;
        }

        for(auto mission : missions){
            std::cout << "MissionHandler: Mission '" << mission.first << "' has " << mission.second.getMissionItems().size() << " waypoints.\n";
        }
        
        // Check if this is a raw mission
        bool isRawMission = !missions[missionId].getMissionItems().empty() && 
                           missions[missionId].getMissionItems()[0].type == MissionType::MAV_RAW_MISSION;
        
        if (isRawMission) {
            if (!missionRaw) {
                std::cerr << "MissionHandler: MissionRaw plugin not initialized!\n";
                return;
            }
            std::cout << "MissionHandler: Uploading raw mission '" << missionId << "'\n";
            auto rawItems = convertToRawMissionItems(missions[missionId]);
            auto result = missionRaw->upload_mission(rawItems);
            if (result == mavsdk::MissionRaw::Result::Success) {
                std::cout << "MissionHandler: Raw mission uploaded successfully (" << rawItems.size() << " items)!\n";
            } else {
                std::cerr << "MissionHandler: Raw mission upload failed: " << result << "\n";
            }
        } else {
            if (!mission) {
                std::cerr << "MissionHandler: Mission plugin not initialized!\n";
                return;
            }
            std::cout << "MissionHandler: Uploading standard mission '" << missionId << "'\n";
            currentMissionPlan = convertToMissionPlan(missions[missionId]);
            auto result = mission->upload_mission(currentMissionPlan);
            if (result == mavsdk::Mission::Result::Success) {
                std::cout << "MissionHandler: Mission uploaded successfully!\n";
            } else {
                std::cerr << "MissionHandler: Mission upload failed: " << result << "\n";
            }
        }
    }
    void initializeMissionPlugin() {
        if (!mavsdk.systems().empty()) {
            mission = std::make_unique<mavsdk::Mission>(mavsdk.systems().at(0));
            missionRaw = std::make_unique<mavsdk::MissionRaw>(mavsdk.systems().at(0));
        }
    }


private:
    std::unordered_map<std::string, MavMission> missions;
    EventBus& bus;
    mavsdk::Mission::MissionPlan convertToMissionPlan(MavMission& mission) {
        mavsdk::Mission::MissionPlan plan;
        for (auto waypoint : mission.getMissionItems()) {
            if (waypoint.type == MissionType::MAV_MISSION) {
                plan.mission_items.push_back(waypoint.missionItem);
            }
        }
        return plan;
    }
    
    std::vector<mavsdk::MissionRaw::MissionItem> convertToRawMissionItems(MavMission& mission) {
        std::vector<mavsdk::MissionRaw::MissionItem> items;
        for (auto waypoint : mission.getMissionItems()) {
            if (waypoint.type == MissionType::MAV_RAW_MISSION) {
                items.push_back(waypoint.rawMissionItem);
            }
        }
        return items;
    }
    
    mavsdk::Mission::MissionPlan currentMissionPlan;
    mavsdk::Mavsdk& mavsdk;
    std::unique_ptr<mavsdk::Mission> mission;
    std::unique_ptr<mavsdk::MissionRaw> missionRaw;
};