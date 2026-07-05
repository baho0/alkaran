#pragma once
#include "ICommand.h"
#include "CommandType.h"
#include "commands/TakeoffCommand.h"
#include "commands/ArmingCommand.h"
#include "commands/LandingCommand.h"
#include "commands/DisarmCommand.h"
#include "commands/RtlCommand.h"
#include "commands/HoldCommand.h"
#include "commands/FixedWingTakeoffCommand.h"
#include "../config/ConfigManager.h"

class CommandManager {
public:
    //CommandManager(VehicleType vehicle_type) : vehicle_type(vehicle_type) {}
    CommandManager() = default;
    ~CommandManager() = default;
    VehicleType vehicle_type;
};