// Gauge preview (sim/): the legacy TWAI driver calls the sketch uses. Frames come from the preview page
// (sim_can_rx in sim.cpp) into a 64-frame receive queue, as canbus_init() configures on the gauge.
#pragma once
#include <stdint.h>
#include "freertos/FreeRTOS.h"

typedef int esp_err_t;

typedef struct {
  union {
    struct {
      uint32_t extd: 1;
      uint32_t rtr: 1;
      uint32_t ss: 1;
      uint32_t self: 1;
      uint32_t dlc_non_comp: 1;
      uint32_t reserved: 27;
    };
    uint32_t flags;
  };
  uint32_t identifier;
  uint8_t data_length_code;
  uint8_t data[8];
} twai_message_t;

#define TWAI_ALERT_RX_QUEUE_FULL  0x00000800
#define TWAI_ALERT_BUS_ERROR      0x00000200
#define TWAI_ALERT_ERR_PASS       0x00001000
#define TWAI_ALERT_BUS_OFF        0x00004000
#define TWAI_ALERT_BUS_RECOVERED  0x00008000

esp_err_t twai_read_alerts(uint32_t *alerts, TickType_t ticks);
esp_err_t twai_receive(twai_message_t *m, TickType_t ticks);
esp_err_t twai_transmit(const twai_message_t *m, TickType_t ticks);
esp_err_t twai_initiate_recovery(void);
esp_err_t twai_start(void);
