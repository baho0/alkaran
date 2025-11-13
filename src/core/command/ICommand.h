#pragma once

#include "CommandType.h"
#include <mavsdk/mavsdk.h>

class ICommand {
public:
    virtual void execute(mavsdk::Mavsdk& mavsdk) = 0;
    virtual CommandType getType() const = 0;

private:
    CommandType type;
};