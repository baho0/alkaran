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
#include <cmath>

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
            // Görev bitince RTL/Land yapmadan hover'da kal
            auto rtl_result = mission->set_return_to_launch_after_mission(false);
            if (rtl_result == mavsdk::Mission::Result::Success) {
                std::cout << "MissionHandler: RTL-after-mission DISABLED (hover on finish).\n";
            } else {
                std::cerr << "MissionHandler: set_return_to_launch_after_mission failed: " << rtl_result << "\n";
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

    // Mission'ın o anki current item'ını değiştir ve mission'ı yeniden başlat
    // (yani MISSION/AUTO moduna geç). PX4 hedef item'a doğrudan uçar ve
    // sonraki WP'leri sırayla takip eder.
    //
    // Kullanım senaryosu: kullanıcı haritadan bir WP'ye "Go To" der → GCS
    // goto_and_continue gönderir → bu fonksiyon çağrılır.
    // Eskiden burada sadece set_current_mission_item çağırılıyordu ve önceden
    // gönderilen action.goto_location komutu uçağı HOLD'a aldığı için mission
    // asla resume olmuyordu. Şimdi set_current_mission_item başarılı olunca
    // start_mission ile mode'u MISSION'a alıyoruz.
    void setCurrentItem(const std::string& missionId, int itemIndex) {
        if (missions.find(missionId) == missions.end()) {
            std::cerr << "MissionHandler: setCurrentItem mission '" << missionId
                      << "' bulunamadi!\n";
            return;
        }
        bool isRawMission = !missions[missionId].getMissionItems().empty() &&
                           missions[missionId].getMissionItems()[0].type == MissionType::MAV_RAW_MISSION;
        if (isRawMission) {
            if (!missionRaw) {
                std::cerr << "MissionHandler: setCurrentItem MissionRaw plugin yok!\n";
                return;
            }
            std::cout << "MissionHandler: setCurrentItem (raw) -> " << itemIndex << "\n";
            auto* mr = missionRaw.get();
            mr->set_current_mission_item_async(itemIndex,
                [mr, itemIndex](mavsdk::MissionRaw::Result r){
                    if (r == mavsdk::MissionRaw::Result::Success) {
                        std::cout << "MissionHandler: current raw item " << itemIndex
                                  << " ayarlandi, mission yeniden baslatiliyor (MISSION mode)...\n";
                        // Mode'u MISSION'a al — yoksa HOLD'da kalır
                        mr->start_mission_async([itemIndex](mavsdk::MissionRaw::Result r2){
                            if (r2 == mavsdk::MissionRaw::Result::Success) {
                                std::cout << "MissionHandler: mission (raw) idx="
                                          << itemIndex << "'den devam ediyor.\n";
                            } else {
                                std::cerr << "MissionHandler: start_mission (raw) basarisiz: "
                                          << r2 << "\n";
                            }
                        });
                    } else {
                        std::cerr << "MissionHandler: setCurrentItem (raw) basarisiz: "
                                  << r << "\n";
                    }
                });
        } else {
            if (!mission) {
                std::cerr << "MissionHandler: setCurrentItem Mission plugin yok!\n";
                return;
            }
            std::cout << "MissionHandler: setCurrentItem (std) -> " << itemIndex << "\n";
            auto* ms = mission.get();
            ms->set_current_mission_item_async(itemIndex,
                [ms, itemIndex](mavsdk::Mission::Result r){
                    if (r == mavsdk::Mission::Result::Success) {
                        std::cout << "MissionHandler: current item " << itemIndex
                                  << " ayarlandi, mission yeniden baslatiliyor (MISSION mode)...\n";
                        ms->start_mission_async([itemIndex](mavsdk::Mission::Result r2){
                            if (r2 == mavsdk::Mission::Result::Success) {
                                std::cout << "MissionHandler: mission idx="
                                          << itemIndex << "'den devam ediyor.\n";
                            } else {
                                std::cerr << "MissionHandler: start_mission basarisiz: "
                                          << r2 << "\n";
                            }
                        });
                    } else {
                        std::cerr << "MissionHandler: setCurrentItem basarisiz: "
                                  << r << "\n";
                    }
                });
        }
    }

    // En son etkin mission ID'sini döndür (yoksa boş)
    std::string getAnyMissionId() const {
        if (missions.empty()) return "";
        return missions.begin()->first;
    }

    // Lat/Lon'a en yakın navigasyon item'ının (NAV_WAYPOINT/NAV_LAND/NAV_LOITER_TO_ALT/
    // NAV_TAKEOFF) raw mission seq'ini döndürür. Bulunamazsa -1.
    //
    // Neden buna ihtiyaç var: GCS'nin UI'sındaki marker indeksi, alkaran'ın PX4'e
    // upload ettiği raw mission'daki seq ile birebir eşleşmiyor. Mission paketinin
    // başına NAV_TAKEOFF + DO_CHANGE_SPEED gibi prefix item'lar, sonuna LOITER_TO_ALT
    // ve LAND ekleniyor. Bu yüzden GCS "wp_index=N" derse, PX4 mission item N
    // genellikle yanlış bir item olur (off-by-2 ya da daha fazla). Lat/Lon
    // GCS tarafından zaten gönderildiği için en güvenilir yol, raw mission içinde
    // koordinata en yakın navigasyon item'ını bulup onun gerçek seq'ini kullanmak.
    int findRawSeqByLatLon(const std::string& missionId,
                           double lat, double lon,
                           double maxMeters = 50.0) {
        auto it = missions.find(missionId);
        if (it == missions.end()) return -1;
        const auto& items = it->second.getMissionItems();

        const int32_t latE7 = static_cast<int32_t>(lat * 1e7);
        const int32_t lonE7 = static_cast<int32_t>(lon * 1e7);

        int    bestSeq = -1;
        double bestSqDeg = 1e30;

        for (const auto& wp : items) {
            if (wp.type != MissionType::MAV_RAW_MISSION) continue;
            const auto& raw = wp.rawMissionItem;
            // Sadece konumu olan navigasyon komutlarını dikkate al.
            if (raw.command != MAV_CMD_NAV_WAYPOINT &&
                raw.command != MAV_CMD_NAV_LAND &&
                raw.command != MAV_CMD_NAV_TAKEOFF &&
                raw.command != MAV_CMD_NAV_LOITER_TO_ALT) continue;
            if (raw.x == 0 && raw.y == 0) continue; // konumsuz item

            double dx = static_cast<double>(raw.x - latE7);
            double dy = static_cast<double>(raw.y - lonE7);
            double sq = dx * dx + dy * dy; // 1e7 ölçeğinde
            if (sq < bestSqDeg) {
                bestSqDeg = sq;
                bestSeq = static_cast<int>(raw.seq);
            }
        }
        if (bestSeq < 0) return -1;
        // Mesafe (yaklaşık metre): bestSqDeg birimi 1e7-derece-kare.
        //   sqrt(bestSqDeg) → derece * 1e7
        //   * 1e-7 → derece
        //   * 111320 m/derece → metre (enlem yönünde; boylamda cos(lat) faktörü
        //   ihmal edildi, küçük WP eşleştirme için yeterli yaklaşıklık).
        double approxMeters = std::sqrt(bestSqDeg) * 1e-7 * 111320.0;
        if (approxMeters > maxMeters) {
            std::cerr << "MissionHandler: findRawSeqByLatLon — en yakin item seq="
                      << bestSeq << " ama " << approxMeters
                      << " m uzakta (max=" << maxMeters << "). Yine de doneliyor.\n";
        }
        std::cout << "MissionHandler: findRawSeqByLatLon (" << lat << "," << lon
                  << ") -> seq=" << bestSeq
                  << " (yaklasik mesafe " << approxMeters << " m)\n";
        return bestSeq;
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