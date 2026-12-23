// Which board this build is for, and the parts of it that differ: display reset / chip select, buttons, pins.
//
//   GAUGE_BOARD_ORIGINAL  the ESP32-S3 board with the TCA9554 expander (default for an ESP32-S3 build)
//   GAUGE_BOARD_REV_A     hardware/gauge_s31, with the ESP32-S31 module (always, for an ESP32-S31 build) or the
//                         ESP32-S3-WROOM-1U-N16R8 on the same pads (uncomment the #define below)
#pragma once
#include <Arduino.h>

#define GAUGE_BOARD_ORIGINAL  1
#define GAUGE_BOARD_REV_A     2

// #define GAUGE_BOARD GAUGE_BOARD_REV_A   // the rev A board with the ESP32-S3 module

#if CONFIG_IDF_TARGET_ESP32S31
  #undef GAUGE_BOARD
  #define GAUGE_BOARD GAUGE_BOARD_REV_A
#elif !defined(GAUGE_BOARD)
  #define GAUGE_BOARD GAUGE_BOARD_ORIGINAL
#endif

// The board's name in the firmware image ("ASTONGAUGE-HW:<name>:"), so an update over CAN can't put another board's
// firmware on this one. The original board has none: its released firmware doesn't carry one.
#if GAUGE_BOARD == GAUGE_BOARD_REV_A
  #include "hardware/gauge_s31/gauge_pins.h"
  #if CONFIG_IDF_TARGET_ESP32S31
    #define BOARD_HW_ID   "a-s31"
    #define BOARD_NAME    "rev A, ESP32-S31"
    #define BOARD_HAS_CAN2 1
  #else
    #define BOARD_HW_ID   "a-s3"
    #define BOARD_NAME    "rev A, ESP32-S3"
    #define BOARD_HAS_CAN2 0
  #endif
  // The display's reset and chip select are on UART0's default pins, which Serial would take over.
  #if !ARDUINO_USB_CDC_ON_BOOT
    #error "Rev A board: select Tools > USB CDC On Boot > Enabled (UART0's pins drive the display's reset and chip select)"
  #endif
  #ifndef BOARD_HAS_PSRAM
    #error "Rev A board: select Tools > PSRAM > OPI PSRAM (the display's framebuffer is in it)"
  #endif
#else
  #define BOARD_HW_ID     ""
  #define BOARD_NAME      "original, ESP32-S3"
  #define BOARD_HAS_CAN2  0
#endif

// Buttons, one bit each, set while pressed. On the original board they are the TCA9554's P5-P8.
#define BTN_NEXT_SCREEN  (1 << 0)
#define BTN_TRIP_RESET   (1 << 1)
#define BTN_TRIP_SWITCH  (1 << 2)
#define BTN_AUX          (1 << 3)   // not used by the firmware
#define BTN_COUNT        4

void board_init();                          // before lcd_init()
void board_ready();                         // the screens are up
bool board_read_buttons(uint8_t *pressed);  // false: no buttons, or the read failed (*pressed is not set)
void board_lcd_reset(bool active);
void board_lcd_select(bool active);
