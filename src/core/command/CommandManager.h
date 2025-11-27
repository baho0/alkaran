#pragma once
#include "ICommand.h"
#include "CommandType.h"
#include "commands/TakeoffCommand.h"
#include "commands/ArmingCommand.h"
#include "commands/LandingCommand.h"
#include "commands/DisarmCommand.h"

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
        case CommandType::LANDING: {
            LandingCommand landingCommand;
            landingCommand.execute(mavsdk);
            break;
        }
        case CommandType::DISARM: {
            DisarmCommand disarmCommand;
            disarmCommand.execute(mavsdk);
            break;
        }
        default:
            break;
        }
    } 
};