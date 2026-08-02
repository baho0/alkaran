#pragma once
#include "ICommand.h"
#include "CommandType.h"
#include "commands/TakeoffCommand.h"
#include "commands/ArmingCommand.h"
#include "commands/LandingCommand.h"
#include "commands/DisarmCommand.h"
#include "commands/RtlCommand.h"
#include "commands/FixedWingTakeoffCommand.h"
#include "commands/GotoCommand.h"
#include "commands/HoldCommand.h"
#include "../config/ConfigManager.h"

class CommandManager {
public:
    //CommandManager(VehicleType vehicle_type) : vehicle_type(vehicle_type) {}
    CommandManager() = default;
    ~CommandManager() = default;
    /*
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

    void executeArmingCommand(mavsdk::Mavsdk& mavsdk) {
        ArmingCommand armingCommand;
        armingCommand.execute(mavsdk);
    }

    void executeTakeoffCommand(mavsdk::Mavsdk& mavsdk, float altitude) {
        TakeoffCommand takeoffCommand;
        takeoffCommand.execute(mavsdk, altitude);
    }

    void executeLandingCommand(mavsdk::Mavsdk& mavsdk) {
        LandingCommand landingCommand;
        landingCommand.execute(mavsdk);
    }

    void executeDisarmCommand(mavsdk::Mavsdk& mavsdk) {
        DisarmCommand disarmCommand;
        disarmCommand.execute(mavsdk);
    }*/
    
    VehicleType vehicle_type;
};