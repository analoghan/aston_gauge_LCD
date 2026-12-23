// CAN, over whichever driver the chip has.
//
// The ESP32-S3 builds use ESP-IDF's legacy TWAI driver. The ESP32-S31's controllers (CAN FD capable) only work with the
// newer node driver, so CANBus_Driver.cpp gives that one the same behaviour: a receive queue, a transmit queue that
// copies the frame, and the same alerts. CAN_NODE_DRIVER 1 uses it on an ESP32-S3 too, to try it on the original board.
#pragma once
#include "GaugeBoard.h"

#ifndef CAN_NODE_DRIVER
  #if CONFIG_IDF_TARGET_ESP32S31
    #define CAN_NODE_DRIVER 1
  #else
    #define CAN_NODE_DRIVER 0
  #endif
#endif

#if CAN_NODE_DRIVER
  #include "driver/twai_types_legacy.h"   // twai_message_t and the alert bits only
  #include "hal/twai_types.h"
#else
  #include "driver/twai.h"
#endif

#if GAUGE_BOARD == GAUGE_BOARD_REV_A
  #define CAN_TX_GPIO     (gpio_num_t)PIN_CAN1_TX
  #define CAN_RX_GPIO     (gpio_num_t)PIN_CAN1_RX
#else
  #define CAN_TX_GPIO     (gpio_num_t)5
  #define CAN_RX_GPIO     (gpio_num_t)4
#endif

#define CANBUS_SPEED    500000   // 500kbps
#define CAN2_SPEED      500000

bool canbus_init();  // Returns true once the driver is installed and started

// CAN1, once canbus_init() has succeeded. As the legacy driver's twai_...() calls.
esp_err_t can_receive(twai_message_t *m, TickType_t ticks);
esp_err_t can_transmit(const twai_message_t *m, TickType_t ticks);   // copies *m
void      can_read_alerts(uint32_t *alerts);     // the TWAI_ALERT_... seen since the last call
void      can_initiate_recovery();               // after TWAI_ALERT_BUS_OFF
void      can_restart();                         // after TWAI_ALERT_BUS_RECOVERED
uint32_t  can_missed_count();                    // frames lost here since boot (receive queue or controller full)

#if BOARD_HAS_CAN2
// CAN2 only listens: it never sends and never acknowledges, so it can't disturb the bus it's on.
bool      can2_init();
esp_err_t can2_receive(twai_message_t *m, TickType_t ticks);
void      can2_counts(uint32_t *missed, uint32_t *bus_errors);
#endif
