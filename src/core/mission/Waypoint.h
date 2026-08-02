#pragma once

#include <mavsdk/plugins/mission/mission.hpp>
#include <mavsdk/plugins/mission_raw/mission_raw.hpp>

enum class MissionType {
    MAV_MISSION,
    MAV_RAW_MISSION
};

struct Waypoint
{
    MissionType type = MissionType::MAV_MISSION;
    mavsdk::Mission::MissionItem missionItem = {};
    mavsdk::MissionRaw::MissionItem rawMissionItem = {};

    // Bu waypoint'e varildiginda Pi kamerasiyla fotograf cekilsin mi.
    // Gorev tipinden bagimsiz tutuluyor: MissionRaw::MissionItem'da
    // camera_action alani yoktur, dolayisiyla raw gorevlerde isaret
    // yalnizca burada tasinabilir.
    bool take_photo = false;
};
