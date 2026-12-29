// Gauge preview (sim/): stand-in for CANBus_Driver.h, on the simulated TWAI driver (sim.cpp).
#pragma once
#include "driver/twai.h"
bool canbus_init();
static inline esp_err_t can_receive(twai_message_t *m, TickType_t ticks) { return twai_receive(m, ticks); }
static inline esp_err_t can_transmit(const twai_message_t *m, TickType_t ticks) { return twai_transmit(m, ticks); }
static inline void can_read_alerts(uint32_t *alerts) { twai_read_alerts(alerts, 0); }
static inline void can_initiate_recovery() { twai_initiate_recovery(); }
extern uint32_t sim_can_missed;   // sim.cpp: the receive queue was full
static inline uint32_t can_missed_count() { return sim_can_missed; }
static inline void can_restart() { twai_start(); }
