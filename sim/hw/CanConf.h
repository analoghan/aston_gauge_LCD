// Gauge preview (sim/): stand-in for CanConf.h (configuration and updates over CAN aren't simulated). The
// update overlay's state is set by the preview page (sim_set_ota in sim.cpp).
#pragma once
#include <Arduino.h>
#include "driver/twai.h"

void command(char *line, Print &out);   // the .ino: the console commands

volatile bool    cc_ota_active = false, cc_ota_restarting = false;
volatile uint8_t cc_ota_pct = 0;

bool cc_from_rx(const twai_message_t &) { return false; }
void cc_load() {}
void run_command(char *line, Print &out) { command(line, out); }
void cmd_canconf(const char *, const char *, Print &out) { out.println("canconf: not available in the preview"); }
void cc_task(void *) { vTaskDelete(NULL); }
