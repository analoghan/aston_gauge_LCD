// Gauge preview (sim/): stand-in for GaugeWifi.h. There is no radio in the preview, but the settings are the gauge's own
// code. A home network called "Away" can't be found, any other is joined at once.
#pragma once
#include <Arduino.h>
#include "WifiHome.h"

static bool sim_bridge_on = false;
static bool sim_home() { return wifi_home.use && strcmp(wifi_home.ssid, "Away"); }
void cmd_wifi(const char *a, const char *rest, Print &out) {
  wifi_home_load();
  if (wifi_home_cmd(a, rest, out)) return;
  const bool json = a && !strcmp(a, "json");
  if (a && !json) { out.println("wifi [json|on|off|home [\"<name>\" \"<password>\"]|own|forget]"); return; }
  WifiNow n = {};
  n.on = sim_bridge_on;
  n.state = n.on ? "on" : "off";
  n.at_home = sim_home();
  n.own = "AstonGauge-0000";
  n.pass = "preview-only";
  n.why = n.on && wifi_home.use && !n.at_home ? "not found" : "";
  strcpy(n.ip, n.at_home ? "192.168.1.50" : "192.168.4.1");
  n.rssi = n.at_home ? -60 : 0;
  wifi_print(out, n, json);
}
