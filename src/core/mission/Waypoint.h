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
};
