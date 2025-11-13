#pragma once
#include "ICommand.h"
#include "CommandType.h"
#include "takeoff/TakeoffCommand.h"
#include "takeoff/ArmingCommand.h"

class CommandManager {
public:
    CommandManager() = default;
    ~CommandManager() = default;

    void executeCommand(CommandType commandType, mavsdk::Mavsdk& mavsdk) {
        switch (commandType)
        {
        case CommandType::ARMING: {
            ArmingCommand armingCommand;
            armingCommand.execute(mavsdk);
            break;
        }
        case CommandType::TAKEOFF: {
            TakeoffCommand takeoffCommand;
            takeoffCommand.execute(mavsdk);
            break;
        }
        default:
            break;
        }
    } 
};