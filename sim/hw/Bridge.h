// Gauge preview (sim/): stand-in for Bridge.h. There is no radio in the preview, but the button, the box, the logo and
// the remembered choice work.
#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include "driver/twai.h"

void bridge_frame(const twai_message_t &) {}

enum BridgeWifi : uint8_t { BR_WIFI_STARTING, BR_WIFI_ON, BR_WIFI_FAILED };
static bool sim_bridge_on = false;
bool bridge_on() { return sim_bridge_on; }
bool bridge_connected() { return false; }
BridgeWifi bridge_wifi() { return sim_bridge_on ? BR_WIFI_ON : BR_WIFI_STARTING; }
const char *bridge_network() { return "AstonGauge-0000"; }
const char *bridge_password() { return "preview-only"; }
void cmd_bridge(const char *a, const char *, Print &out) {
  if (a) {
    sim_bridge_on = !strcmp(a, "on");
    Preferences p;
    p.begin("wifi", false);
    p.putUChar("on", sim_bridge_on ? 1 : 0);
    p.end();
  }
  out.printf("bridge: %s (preview: no radio)\n", sim_bridge_on ? "on" : "off");
}
bool bridge_start_saved() {
  Preferences p;
  p.begin("wifi", true);
  const bool on = p.getUChar("on", 0) != 0;
  p.end();
  return on;
}
