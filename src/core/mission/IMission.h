#pragma once
#include <vector>
#include <mavsdk/plugins/mission/mission.hpp>
#include "Waypoint.h"

class IMission {
public:
    virtual ~IMission() = default;

    virtual void addMissionItem(const Waypoint& item) = 0;
    virtual void deleteMissionItem(size_t index) = 0;
    virtual const std::vector<Waypoint>& getMissionItems() = 0;
private:
    //std::vector<Waypoint> _missionItems;
};