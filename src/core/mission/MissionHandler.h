#pragma once

#include "MavMission.h"
#include "IMission.h"
#include <unordered_map>
#include <string>
#include "../eventbus/EventBus.h"
#include "../eventbus/Events.h"
#include "../config/ConfigManager.h"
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
#include <unordered_set>
#include <cmath>
#include <sstream>

class MissionHandler {
public:
    // Init listesi uye bildirim sirasiyla ayni olmali (-Wreorder).
    MissionHandler(mavsdk::Mavsdk& mavsdk, EventBus& bus, const MissionConfig& config)
        : bus(bus), config(config), mavsdk(mavsdk) {}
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
            publishStartResult(missionId, false, "mission not found");
            return;
        }

        // systems().at(0) bagli arac yokken std::out_of_range atardi.
        auto systems = mavsdk.systems();
        if (systems.empty() || systems.front() == nullptr) {
            std::cerr << "MissionHandler: No system connected, cannot start mission '"
                      << missionId << "'!\n";
            publishStartResult(missionId, false, "no system connected");
            return;
        }

        std::cout << "MissionHandler: Starting mission '" << missionId << "'\n";

        // Fotograf cekme aksiyonlarini dogru goreve eslemek icin calismakta olan
        // gorevi takip et ve ilerleme takibini sifirla. currentRunningMissionId
        // MAVSDK ilerleme thread'inden de okundugu icin kilit altinda yazilir.
        {
            std::lock_guard<std::mutex> lock(missionsMutex);
            currentRunningMissionId = missionId;
            // Yeni kosu: onceki gorevden kalan "cekildi" isaretlerini temizle.
            photographedWaypoints.clear();
        }
        lastProgressIndex = -1;

        // Check if this is a raw mission
        bool isRawMission = !items.empty() && items[0].type == MissionType::MAV_RAW_MISSION;
        // Hangi ilerleme geri cagrisinin dinlenecegini belirler; arm'dan ONCE
        // ayarlanmali, cunku PX4 arm sonrasi hemen ilerleme yayinlayabilir.
        currentRunningIsRaw = isRawMission;

        const int photoCount = countPhotoWaypoints(items);
        std::cout << "MissionHandler: Mission '" << missionId << "' is "
                  << (isRawMission ? "RAW" : "standard") << " with " << photoCount
                  << " photo waypoint(s).\n";

        mavsdk::Action action{systems.front()};
        auto arm_result = action.arm();
        if (arm_result != mavsdk::Action::Result::Success) {
            std::cerr << "MissionHandler: Arming failed (" << arm_result
                      << "), not starting mission '" << missionId << "'.\n";
            publishStartResult(missionId, false, "arming failed");
            return;
        }

        if (isRawMission) {
            if (!missionRaw) {
                std::cerr << "MissionHandler: MissionRaw plugin not initialized!\n";
                publishStartResult(missionId, false, "mission_raw plugin not initialized");
                return;
            }
            missionRaw->start_mission_async([this, missionId](mavsdk::MissionRaw::Result result) {
                const bool ok = (result == mavsdk::MissionRaw::Result::Success);
                if (ok) {
                    std::cout << "MissionHandler: Raw mission started successfully!\n";
                } else {
                    std::cerr << "MissionHandler: Raw mission start failed: " << result << "\n";
                }
                publishStartResult(missionId, ok, resultToString(result));
            });
        } else {
            if (!mission) {
                std::cerr << "MissionHandler: Mission plugin not initialized!\n";
                publishStartResult(missionId, false, "mission plugin not initialized");
                return;
            }
            mission->start_mission_async([this, missionId](mavsdk::Mission::Result result) {
                const bool ok = (result == mavsdk::Mission::Result::Success);
                if (ok) {
                    std::cout << "MissionHandler: Mission started successfully!\n";
                } else {
                    std::cerr << "MissionHandler: Mission start failed: " << result << "\n";
                }
                publishStartResult(missionId, ok, resultToString(result));
            });
        }
    }

    void uploadMission(const std::string& missionId) {
        std::vector<Waypoint> items;
        if (!copyMissionItems(missionId, items)) {
            std::cerr << "MissionHandler: Mission '" << missionId << "' not found!\n";
            publishUploadResult(missionId, false, "mission not found");
            return;
        }

        logMissionSummary();

        // Check if this is a raw mission
        bool isRawMission = !items.empty() && items[0].type == MissionType::MAV_RAW_MISSION;

        if (isRawMission) {
            if (!missionRaw) {
                std::cerr << "MissionHandler: MissionRaw plugin not initialized!\n";
                publishUploadResult(missionId, false, "mission_raw plugin not initialized");
                return;
            }
            std::cout << "MissionHandler: Uploading raw mission '" << missionId << "'\n";
            auto rawItems = convertToRawMissionItems(items);
            logRawItems(rawItems);
            auto result = missionRaw->upload_mission(rawItems);
            const bool ok = (result == mavsdk::MissionRaw::Result::Success);
            if (ok) {
                std::cout << "MissionHandler: Raw mission uploaded successfully (" << rawItems.size() << " items)!\n";
            } else {
                std::cerr << "MissionHandler: Raw mission upload failed: " << result << "\n";
            }
            publishUploadResult(missionId, ok, resultToString(result));
        } else {
            if (!mission) {
                std::cerr << "MissionHandler: Mission plugin not initialized!\n";
                publishUploadResult(missionId, false, "mission plugin not initialized");
                return;
            }
            std::cout << "MissionHandler: Uploading standard mission '" << missionId << "'\n";
            currentMissionPlan = convertToMissionPlan(items);
            logMissionItems(currentMissionPlan);
            auto result = mission->upload_mission(currentMissionPlan);
            const bool ok = (result == mavsdk::Mission::Result::Success);
            if (ok) {
                std::cout << "MissionHandler: Mission uploaded successfully!\n";
            } else {
                std::cerr << "MissionHandler: Mission upload failed: " << result << "\n";
            }
            publishUploadResult(missionId, ok, resultToString(result));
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
            // tetikleyebilmek icin gorev ilerlemesini dinle. Standart ve raw
            // gorevler AYRI plugin'lerden ilerleme bildirir; ikisine de abone
            // olunmali, aksi halde raw gorevlerde hic fotograf cekilmez.
            mission->subscribe_mission_progress([this](mavsdk::Mission::MissionProgress progress) {
                this->onMissionProgress(progress);
            });
            missionRaw->subscribe_mission_progress(
                [this](mavsdk::MissionRaw::MissionProgress progress) {
                    this->onRawMissionProgress(progress);
                });
        } catch (const std::exception& e) {
            std::cerr << "MissionHandler: Failed to initialize mission plugins: " << e.what() << "\n";
            mission.reset();
            missionRaw.reset();
        }
    }


    // --- Teshis ciktilari (public: bagimsiz olarak test edilebilsinler) ---
    // Yuklenen ogeleri oldugu gibi bas. Waypoint'te yavaslama sikayetlerinde
    // suclu neredeyse her zaman bu satirlarda gorunur:
    //   * param1 (hold) > 0        -> arac waypoint'te bekliyor
    //   * param4 (yaw) NaN degil   -> arac waypoint'te o yone donuyor
    //   * DO_CHANGE_SPEED / speed  -> hiz gercekten degistiriliyor
    //   * autocontinue 0           -> gorev o ogede duruyor
    static void logRawItems(const std::vector<mavsdk::MissionRaw::MissionItem>& items) {
        std::cout << "MissionHandler: --- yuklenecek RAW ogeler (" << items.size() << ") ---\n";
        for (const auto& it : items) {
            std::cout << "  seq=" << it.seq << " cmd=" << it.command << " frame=" << int(it.frame)
                      << " cur=" << int(it.current) << " autocont=" << int(it.autocontinue)
                      << " p1(hold)=" << it.param1 << " p2(acc)=" << it.param2
                      << " p3=" << it.param3 << " p4(yaw)=" << it.param4
                      << " x=" << it.x << " y=" << it.y << " z=" << it.z << "\n";
        }
    }

    // Yuklenen ogeleri ve HER WAYPOINT ICIN PX4'un izin verecegi en yuksek
    // gecis hizini basar. "Waypoint'te yavasliyor" sikayetinin cevabi bu
    // tablodadir: v_max, istenen hizin altindaysa arac orada yavaslamak
    // ZORUNDADIR - sebep gorevin geometrisi ve kabul yaricapidir, kod degil.
    void logMissionItems(const mavsdk::Mission::MissionPlan& plan) const {
        const auto& items = plan.mission_items;
        std::cout << "MissionHandler: --- yuklenecek ogeler (" << items.size() << ") ---\n";

        float carriedSpeed = std::numeric_limits<float>::quiet_NaN();
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& it = items[i];
            if (std::isfinite(it.speed_m_s)) {
                carriedSpeed = it.speed_m_s;
            }
            std::cout << "  #" << i << " lat=" << it.latitude_deg << " lon=" << it.longitude_deg
                      << " alt=" << it.relative_altitude_m
                      << " fly_through=" << (it.is_fly_through ? "true" : "false")
                      << " speed=" << it.speed_m_s << " acc_rad=" << it.acceptance_radius_m
                      << " yaw=" << it.yaw_deg << " loiter=" << it.loiter_time_s
                      << " cam=" << it.camera_action;

            float legIn = 0.0f, legOut = 0.0f, turnDeg = 0.0f;
            if (cornerGeometry(items, i, legIn, legOut, turnDeg)) {
                const float vmax = cornerSpeedLimit(turnDeg, it.acceptance_radius_m);
                std::cout << "  | bacak " << legIn << "->" << legOut << " m, sapma " << turnDeg
                          << " derece, PX4 max gecis hizi " << vmax << " m/s";
                if (std::isfinite(carriedSpeed) && vmax < carriedSpeed) {
                    std::cout << "  <<< " << carriedSpeed << " m/s ISTENDI, BURADA YAVASLAR";
                }
            }
            std::cout << "\n";
        }
        std::cout << "MissionHandler: v_max = sqrt(MPC_ACC_HOR(" << config.horizontal_accel_m_s2
                  << ") * kabul_yaricapi * tan(sapma_acisi_tumleyeni / 2)). Yavaslamayi azaltmak "
                     "icin: config.json'da mission.acceptance_radius_m'yi buyut, aracta "
                     "MPC_ACC_HOR'u yukselt ya da GCS'te waypoint'leri seyrelt.\n";
    }

    // Waypoint i'nin oncesindeki/sonrasindaki bacak uzunluklari ve rotadaki
    // sapma acisi (0 derece = dumduz devam, 90 derece = dik donus).
    static bool cornerGeometry(const std::vector<mavsdk::Mission::MissionItem>& items,
                               std::size_t i, float& legIn, float& legOut, float& turnDeg) {
        if (i == 0 || i + 1 >= items.size()) {
            return false;
        }
        const auto& a = items[i - 1];
        const auto& b = items[i];
        const auto& c = items[i + 1];
        if (!std::isfinite(a.latitude_deg) || !std::isfinite(b.latitude_deg) ||
            !std::isfinite(c.latitude_deg)) {
            return false;
        }

        // Duz-yeryuzu yaklasimi; birkac yuz metrelik bacaklarda hatasi ihmal
        // edilebilir ve bize sadece aci/uzunluk lazim.
        constexpr double kMetersPerDeg = 111320.0;
        const double scale = std::cos(b.latitude_deg * M_PI / 180.0) * kMetersPerDeg;
        const double ax = (a.longitude_deg - b.longitude_deg) * scale;
        const double ay = (a.latitude_deg - b.latitude_deg) * kMetersPerDeg;
        const double cx = (c.longitude_deg - b.longitude_deg) * scale;
        const double cy = (c.latitude_deg - b.latitude_deg) * kMetersPerDeg;

        legIn = static_cast<float>(std::hypot(ax, ay));
        legOut = static_cast<float>(std::hypot(cx, cy));
        if (legIn <= 0.01f || legOut <= 0.01f) {
            return false;
        }

        // Gelen yon = b - a = -(a - b); giden yon = c - b.
        const double dot = (-ax) * cx + (-ay) * cy;
        double cosTurn = dot / (double(legIn) * double(legOut));
        cosTurn = std::max(-1.0, std::min(1.0, cosTurn));
        turnDeg = static_cast<float>(std::acos(cosTurn) * 180.0 / M_PI);
        return true;
    }

    // PX4'un FlightTaskAutoLineSmoothVel'de kullandigi sinir:
    //   v_max = sqrt(MPC_ACC_HOR * r * tan(alpha / 2)),  alpha = 180 - sapma.
    float cornerSpeedLimit(float turnDeg, float acceptanceRadius) const {
        const float radius = std::isfinite(acceptanceRadius) && acceptanceRadius > 0.0f
                                 ? acceptanceRadius
                                 : 3.0f; // MAVSDK'nin fly-through varsayilani
        const double alpha = (180.0 - double(turnDeg)) * M_PI / 180.0;
        const double t = std::tan(alpha / 2.0);
        if (!(t > 0.0)) {
            return 0.0f;
        }
        return static_cast<float>(std::sqrt(double(config.horizontal_accel_m_s2) * radius * t));
    }


private:
    std::mutex missionsMutex;
    std::unordered_map<std::string, MavMission> missions;
    EventBus& bus;

    void publishUploadResult(const std::string& missionId, bool success, const std::string& message) {
        bus.publish(MissionUploadResultEvent{missionId, success, message});
    }

    void publishStartResult(const std::string& missionId, bool success, const std::string& message) {
        bus.publish(MissionStartResultEvent{missionId, success, message});
    }

    // MAVSDK sonuc enum'lari operator<< tanimlar; string'e cevirip olaya koyuyoruz.
    template <typename Result>
    static std::string resultToString(Result result) {
        std::ostringstream out;
        out << result;
        return out.str();
    }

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

    static int countPhotoWaypoints(const std::vector<Waypoint>& items) {
        int count = 0;
        for (const auto& wp : items) {
            if (wp.take_photo) {
                ++count;
            }
        }
        return count;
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

    // --- Gorev ilerlemesi -> fotograf tetiklemesi -------------------------
    //
    // DIKKAT - progress.current "VARILAN" waypoint degil, "GIDILMEKTE OLAN"
    // waypoint'tir. MAVSDK kaynagi:
    //     MISSION_ITEM_REACHED seq=N  ->  progress.current = N + 1
    //     MISSION_CURRENT      seq=N  ->  progress.current = N
    // Yani current == N geldiginde arac N-1'e VARMIS ve N'e dogru yola
    // cikmistir. Fotograf N-1 icin cekilmelidir; current'i dogrudan indeks
    // olarak kullanmak fotografi bir waypoint ERKEN cektirir ve son
    // waypoint'in fotografi hic cekilmez.
    //
    // Iki plugin indeksi farkli anlamda kullanir:
    //   * Mission     : MissionItem indeksi (MAVSDK ham indeksi geri esler)
    //   * MissionRaw  : ham MAVLink 'seq' degeri (esleme yok)
    // Ikisi de MISSION_CURRENT dinledigi icin, calisan gorev tipiyle
    // eslesmeyen geri cagri yok sayilmazsa ayni kare iki kez cekilir.

    void onMissionProgress(const mavsdk::Mission::MissionProgress& progress) {
        if (currentRunningIsRaw) {
            return; // raw gorev calisiyor, standart plugin'in raporu gecersiz
        }
        handleProgress(progress.current, /*byRawSeq=*/false);
    }

    void onRawMissionProgress(const mavsdk::MissionRaw::MissionProgress& progress) {
        if (!currentRunningIsRaw) {
            return; // standart gorev calisiyor
        }
        handleProgress(progress.current, /*byRawSeq=*/true);
    }

    void handleProgress(int current, bool byRawSeq) {
        // Ucuz kisa devre: ayni current pes pese birden cok kez bildirilebilir.
        if (current < 0 || current == lastProgressIndex) {
            return;
        }
        lastProgressIndex = current;

        // current == N  =>  N-1'e varildi.
        const int reached = current - 1;
        if (reached < 0) {
            return; // gorev daha yeni basladi, henuz hicbir waypoint'e varilmadi
        }

        Waypoint wp;
        if (!findWaypoint(reached, byRawSeq, wp) || !wp.take_photo) {
            return;
        }

        // ASIL mukerrer korumasi burada: her waypoint icin gorev kosusu boyunca
        // en fazla bir fotograf. lastProgressIndex tek basina YETMEZ, cunku
        // ilerleme degeri GERI gidebilir ve sonra tekrar ilerleyebilir:
        //   MISSION_ITEM_REACHED N -> current=N+1   (N icin cekildi)
        //   gec/sirasiz MISSION_CURRENT seq=N-1 -> current=N-1  (N-2 tekrar!)
        //   MISSION_CURRENT seq=N+1 -> current=N+1  (N tekrar!)
        // Telemetri linki paketleri geciktirdiginde/sirasini bozdugunda tek bir
        // eski MISSION_CURRENT iki mukerrer cekime yol aciyordu.
        if (!markPhotographed(reached)) {
            std::cout << "MissionHandler: Waypoint " << reached
                      << " icin fotograf zaten cekilmisti, mukerrer istek yok sayildi.\n";
            return;
        }
        capturePhoto(reached);
    }

    // Waypoint'i "fotografi cekildi" olarak isaretler; ilk kez isaretlendiyse
    // true, daha once cekildiyse false doner.
    bool markPhotographed(int reached) {
        std::lock_guard<std::mutex> lock(missionsMutex);
        return photographedWaypoints.insert(reached).second;
    }

    bool findWaypoint(int reached, bool byRawSeq, Waypoint& out) {
        std::lock_guard<std::mutex> lock(missionsMutex);
        auto it = missions.find(currentRunningMissionId);
        if (it == missions.end()) {
            return false;
        }
        const auto& items = it->second.getMissionItems();

        if (byRawSeq) {
            // Raw'da vektor indeksi yerine seq ile esle: filtrelenen ogeler
            // yuzunden ikisi ayrisabilir.
            for (const auto& wp : items) {
                if (wp.type == MissionType::MAV_RAW_MISSION &&
                    static_cast<int>(wp.rawMissionItem.seq) == reached) {
                    out = wp;
                    return true;
                }
            }
            return false;
        }

        if (reached >= static_cast<int>(items.size())) {
            return false;
        }
        out = items[reached];
        return true;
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
    MissionConfig config;
    mavsdk::Mavsdk& mavsdk;
    std::unique_ptr<mavsdk::Mission> mission;
    std::unique_ptr<mavsdk::MissionRaw> missionRaw;

    // Fotograf cekme aksiyonu takibi: calismakta olan gorev ve son islenen
    // ilerleme indeksi (ayni waypoint icin mukerrer tetiklemeyi onlemek icin).
    std::string currentRunningMissionId; // missionsMutex ile korunur
    // Bu kosuda fotografi cekilmis waypoint'ler (missionsMutex ile korunur).
    std::unordered_set<int> photographedWaypoints;
    std::atomic<int> lastProgressIndex{-1};
    // Calisan gorev raw mi: hangi ilerleme geri cagrisinin gecerli oldugunu
    // belirler (iki plugin de MISSION_CURRENT dinliyor).
    std::atomic<bool> currentRunningIsRaw{false};
};