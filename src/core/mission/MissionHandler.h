#pragma once

#include "MavMission.h"
#include "IMission.h"
#include <unordered_map>
#include <string>
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include <mavsdk/mavsdk.hpp>
#include <mavsdk/plugins/action/action.hpp>
#include <mavsdk/plugins/mission/mission.hpp>
#include <mavsdk/plugins/mission_raw/mission_raw.hpp>
#include <memory>
#include <iostream>
#include <mutex>
#include <vector>
#include <atomic>
#include <exception>

class MissionHandler {
public:
    // Init listesi uye bildirim sirasiyla ayni olmali (-Wreorder).
    MissionHandler(mavsdk::Mavsdk& mavsdk, EventBus& bus) : bus(bus), mavsdk(mavsdk) {}
    ~MissionHandler() = default;

    // missions haritasi GCS thread'inden (addMission) ve MAVSDK ilerleme
    // geri cagrisindan (onMissionProgress) erisildigi icin mutex ile korunur;
    // rehash sirasinda okuma yapmak cokmeye yol acar.
    bool hasMission(const std::string& missionId) {
        std::lock_guard<std::mutex> lock(missionsMutex);
        return missions.find(missionId) != missions.end();
    }
    void deleteMission(const std::string& missionId) {
        std::lock_guard<std::mutex> lock(missionsMutex);
        missions.erase(missionId);
    }
    void addMission(const std::string& missionId, const MavMission& mission) {
        std::lock_guard<std::mutex> lock(missionsMutex);
        missions[missionId] = mission;
    }

    void startMission(const std::string& missionId) {
        std::vector<Waypoint> items;
        if (!copyMissionItems(missionId, items)) {
            std::cerr << "MissionHandler: Mission '" << missionId << "' not found!\n";
            return;
        }

        // systems().at(0) bagli arac yokken std::out_of_range atardi.
        auto systems = mavsdk.systems();
        if (systems.empty() || systems.front() == nullptr) {
            std::cerr << "MissionHandler: No system connected, cannot start mission '"
                      << missionId << "'!\n";
            return;
        }

        std::cout << "MissionHandler: Starting mission '" << missionId << "'\n";

        // Fotograf cekme aksiyonlarini dogru goreve eslemek icin calismakta olan
        // gorevi takip et ve ilerleme takibini sifirla. currentRunningMissionId
        // MAVSDK ilerleme thread'inden de okundugu icin kilit altinda yazilir.
        {
            std::lock_guard<std::mutex> lock(missionsMutex);
            currentRunningMissionId = missionId;
        }
        lastProgressIndex = -1;

        mavsdk::Action action{systems.front()};
        auto arm_result = action.arm();
        if (arm_result != mavsdk::Action::Result::Success) {
            std::cerr << "MissionHandler: Arming failed (" << arm_result
                      << "), not starting mission '" << missionId << "'.\n";
            return;
        }

        // Check if this is a raw mission
        bool isRawMission = !items.empty() && items[0].type == MissionType::MAV_RAW_MISSION;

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
        std::vector<Waypoint> items;
        if (!copyMissionItems(missionId, items)) {
            std::cerr << "MissionHandler: Mission '" << missionId << "' not found!\n";
            return;
        }

        logMissionSummary();

        // Check if this is a raw mission
        bool isRawMission = !items.empty() && items[0].type == MissionType::MAV_RAW_MISSION;

        if (isRawMission) {
            if (!missionRaw) {
                std::cerr << "MissionHandler: MissionRaw plugin not initialized!\n";
                return;
            }
            std::cout << "MissionHandler: Uploading raw mission '" << missionId << "'\n";
            auto rawItems = convertToRawMissionItems(items);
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
            currentMissionPlan = convertToMissionPlan(items);
            auto result = mission->upload_mission(currentMissionPlan);
            if (result == mavsdk::Mission::Result::Success) {
                std::cout << "MissionHandler: Mission uploaded successfully!\n";
            } else {
                std::cerr << "MissionHandler: Mission upload failed: " << result << "\n";
            }
        }
    }
    void initializeMissionPlugin() {
        // systems() her cagrida kopya dondurur; bir kez alip kullaniyoruz.
        auto systems = mavsdk.systems();
        if (systems.empty() || systems.front() == nullptr) {
            std::cerr << "MissionHandler: No system available, mission plugins not initialized.\n";
            return;
        }

        try {
            mission = std::make_unique<mavsdk::Mission>(systems.front());
            missionRaw = std::make_unique<mavsdk::MissionRaw>(systems.front());

            // Waypoint'lere ulasildikca kamera (fotograf cekme) aksiyonunu
            // tetikleyebilmek icin gorev ilerlemesini dinle.
            mission->subscribe_mission_progress([this](mavsdk::Mission::MissionProgress progress) {
                this->onMissionProgress(progress);
            });
        } catch (const std::exception& e) {
            std::cerr << "MissionHandler: Failed to initialize mission plugins: " << e.what() << "\n";
            mission.reset();
            missionRaw.reset();
        }
    }


private:
    std::mutex missionsMutex;
    std::unordered_map<std::string, MavMission> missions;
    EventBus& bus;

    // Waypoint'leri kilit altinda kopyalar: cagiran taraf haritadaki referansla
    // degil kendi kopyasiyla calisir, boylece eszamanli addMission bir rehash
    // yapip referansi gecersiz kilamaz.
    bool copyMissionItems(const std::string& missionId, std::vector<Waypoint>& out) {
        std::lock_guard<std::mutex> lock(missionsMutex);
        auto it = missions.find(missionId);
        if (it == missions.end()) {
            return false;
        }
        out = it->second.getMissionItems();
        return true;
    }

    void logMissionSummary() {
        std::lock_guard<std::mutex> lock(missionsMutex);
        for (auto& entry : missions) {
            std::cout << "MissionHandler: Mission '" << entry.first << "' has "
                      << entry.second.getMissionItems().size() << " waypoints.\n";
        }
    }

    static mavsdk::Mission::MissionPlan convertToMissionPlan(const std::vector<Waypoint>& waypoints) {
        mavsdk::Mission::MissionPlan plan;
        for (const auto& waypoint : waypoints) {
            if (waypoint.type == MissionType::MAV_MISSION) {
                plan.mission_items.push_back(waypoint.missionItem);
            }
        }
        return plan;
    }

    static std::vector<mavsdk::MissionRaw::MissionItem> convertToRawMissionItems(const std::vector<Waypoint>& waypoints) {
        std::vector<mavsdk::MissionRaw::MissionItem> items;
        for (const auto& waypoint : waypoints) {
            if (waypoint.type == MissionType::MAV_RAW_MISSION) {
                items.push_back(waypoint.rawMissionItem);
            }
        }
        return items;
    }

    // Gorev ilerlemesi her degistiginde cagrilir (MAVSDK thread'i). Ulasilan
    // waypoint'in kamera aksiyonu TakePhoto ise (mock) fotograf cekme
    // fonksiyonunu tetikler.
    void onMissionProgress(const mavsdk::Mission::MissionProgress& progress) {
        // Ayni waypoint icin tekrar tetiklenmeyi onle.
        if (progress.current < 0 || progress.current == lastProgressIndex) {
            return;
        }
        lastProgressIndex = progress.current;

        Waypoint wp;
        {
            std::lock_guard<std::mutex> lock(missionsMutex);
            auto it = missions.find(currentRunningMissionId);
            if (it == missions.end()) {
                return;
            }
            const auto& items = it->second.getMissionItems();
            if (progress.current >= static_cast<int>(items.size())) {
                return;
            }
            wp = items[progress.current];
        }

        if (wp.type == MissionType::MAV_MISSION &&
            wp.missionItem.camera_action == mavsdk::Mission::MissionItem::CameraAction::TakePhoto) {
            capturePhoto(progress.current);
        }
    }

    // Cekim istegi olay veriyoluna birakilir; CameraManager bunu kendi is
    // parcaciginda isler. Boylece MAVSDK'nin gorev ilerleme geri cagrisi
    // fotograf cekimi boyunca bloke olmaz.
    void capturePhoto(int waypointIndex) {
        std::string missionId;
        {
            std::lock_guard<std::mutex> lock(missionsMutex);
            missionId = currentRunningMissionId;
        }
        std::cout << "MissionHandler: Waypoint " << waypointIndex
                  << " icin fotograf istegi gonderiliyor (TakePhoto aksiyonu)\n";
        bus.publish(PhotoCaptureRequestEvent{waypointIndex, missionId});
    }

    mavsdk::Mission::MissionPlan currentMissionPlan;
    mavsdk::Mavsdk& mavsdk;
    std::unique_ptr<mavsdk::Mission> mission;
    std::unique_ptr<mavsdk::MissionRaw> missionRaw;

    // Fotograf cekme aksiyonu takibi: calismakta olan gorev ve son islenen
    // ilerleme indeksi (ayni waypoint icin mukerrer tetiklemeyi onlemek icin).
    std::string currentRunningMissionId; // missionsMutex ile korunur
    std::atomic<int> lastProgressIndex{-1};
};