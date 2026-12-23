// Gauge preview (sim/): stand-in for GaugeBoard.h. The buttons come from the preview page (sim_set_buttons in sim.cpp).
#pragma once
#include <Arduino.h>
#define GAUGE_BOARD_ORIGINAL  1
#define GAUGE_BOARD_REV_A     2
#define GAUGE_BOARD           GAUGE_BOARD_ORIGINAL
#define BOARD_HW_ID           ""
#define BOARD_NAME            "preview"
#define BOARD_HAS_CAN2        0
#define BTN_NEXT_SCREEN  (1 << 0)
#define BTN_TRIP_RESET   (1 << 1)
#define BTN_TRIP_SWITCH  (1 << 2)
#define BTN_AUX          (1 << 3)
void board_init();
void board_ready();
bool board_read_buttons(uint8_t *pressed);
