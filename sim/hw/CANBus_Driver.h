// Gauge preview (sim/): stand-in for CANBus_Driver.h. canbus_init() "installs" the simulated driver (sim.cpp).
#pragma once
#include "driver/twai.h"
bool canbus_init();
