#pragma once

#include "MavMission.h"
#include "IMission.h"
#include <unordered_map>
#include <string>
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/plugins/mission/mission.hpp>
#include <mavsdk/plugins/mission_raw/mission_raw.hpp>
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

        // Fotograf cekme aksiyonlarini dogru goreve eslemek icin calismakta olan
        // gorevi takip et ve ilerleme takibini sifirla.
        currentRunningMissionId = missionId;
        lastProgressIndex = -1;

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

            // Waypoint'lere ulasildikca kamera (fotograf cekme) aksiyonunu
            // tetikleyebilmek icin gorev ilerlemesini dinle.
            mission->subscribe_mission_progress([this](mavsdk::Mission::MissionProgress progress) {
                this->onMissionProgress(progress);
            });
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

    // Gorev ilerlemesi her degistiginde cagrilir. Ulasilan waypoint'in kamera
    // aksiyonu TakePhoto ise (mock) fotograf cekme fonksiyonunu tetikler.
    void onMissionProgress(const mavsdk::Mission::MissionProgress& progress) {
        // Ayni waypoint icin tekrar tetiklenmeyi onle.
        if (progress.current < 0 || progress.current == lastProgressIndex) {
            return;
        }
        lastProgressIndex = progress.current;

        auto it = missions.find(currentRunningMissionId);
        if (it == missions.end()) {
            return;
        }

        const auto& items = it->second.getMissionItems();
        if (progress.current >= static_cast<int>(items.size())) {
            return;
        }

        const Waypoint& wp = items[progress.current];
        if (wp.type == MissionType::MAV_MISSION &&
            wp.missionItem.camera_action == mavsdk::Mission::MissionItem::CameraAction::TakePhoto) {
            capturePhoto(progress.current);
        }
    }

    // MOCK: Gercek fotograf cekme scripti entegrasyonu buraya eklenecek.
    void capturePhoto(int waypointIndex) {
        std::cout << "MissionHandler: [MOCK] Waypoint " << waypointIndex
                  << " icin fotograf cekiliyor (TakePhoto aksiyonu)\n";
        // TODO: Burada gercek fotograf cekme scripti/komutu calistirilacak.
    }

    mavsdk::Mission::MissionPlan currentMissionPlan;
    mavsdk::Mavsdk& mavsdk;
    std::unique_ptr<mavsdk::Mission> mission;
    std::unique_ptr<mavsdk::MissionRaw> missionRaw;

    // Fotograf cekme aksiyonu takibi: calismakta olan gorev ve son islenen
    // ilerleme indeksi (ayni waypoint icin mukerrer tetiklemeyi onlemek icin).
    std::string currentRunningMissionId;
    int lastProgressIndex = -1;
};