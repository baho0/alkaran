#pragma once

#include "IMission.h"
#include "Waypoint.h"

class MavMission : public IMission {
public:
    MavMission() = default;
    ~MavMission() override = default;

    void addMissionItem(const Waypoint& item) override {
        _missionItems.push_back(item);
    }

    void deleteMissionItem(size_t index) override {
        if (index < _missionItems.size()) {
            _missionItems.erase(_missionItems.begin() + index);
        }
    }

    const std::vector<Waypoint>& getMissionItems() override {
        return _missionItems;
    }
private:
    std::vector<Waypoint> _missionItems;
};