// ---------------------------------------------------------------------------
// The gauge's Wi-Fi radio
// ---------------------------------------------------------------------------
// Hosts the gauge's own WPA2 network, or joins the home network (WifiHome.h: the settings and the console commands).
// What the Wi-Fi is for is in Bridge.h, which also remembers on or off. There is no web page.
//
// With a home network chosen: join it; if that takes over WIFI_JOIN_MS, or it's lost for WIFI_LOST_MS and can't be
// joined again, host the gauge's own network and look for the home network now and then, while nobody is connected.
//
// Threads: the console only sets wifi_want and the settings; the "WiFi" task (core 0) does all with the radio, so the
// display loop never waits on it. No task and no radio before the first 'wifi on'.
#pragma once

#include <WiFi.h>
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "WifiHome.h"

static const uint32_t WIFI_JOIN_MS       = 15000;
static const uint32_t WIFI_LOST_MS       = 15000;
static const uint32_t WIFI_LOOK_MS       = 60000;   // looking for the home network, when it wasn't there
static const uint32_t WIFI_LOOK_AGAIN_MS = 600000;  // ...when it was, but wouldn't have us (the password?)
static const uint32_t WIFI_APPLY_MS      = 1500;

enum WifiState : uint8_t { WIFI_T_OFF, WIFI_T_STARTING, WIFI_T_ON, WIFI_T_STOPPING, WIFI_T_FAILED };
static const char *const WIFI_STATE_NAMES[] = { "off", "starting", "on", "stopping", "failed to start" };

static volatile bool     wifi_want = false;
static volatile uint8_t  wifi_state = WIFI_T_OFF;
static volatile bool     wifi_at_home = false;    // on, and joined the home network (or: the gauge's own is up)
static volatile uint32_t wifi_ip = 0;
static TaskHandle_t      wifi_task_handle = NULL;
static char              wifi_ssid[24] = "", wifi_pass[13] = "";   // the gauge's own network; the password is the app's key
static const char *volatile wifi_why = "";        // why the home network couldn't be joined
static volatile uint8_t  wifi_reason = 0;         // of the last failed try, from the Wi-Fi's event task
static volatile uint32_t wifi_fails = 0;

// This gauge's own password, made once and kept in flash. The radio must be on: it feeds the random generator.
static bool wifi_load_password() {
  Preferences p;
  if (!p.begin("wifi", false)) return false;
  String s = p.getString("pass", "");
  if (s.length() != sizeof(wifi_pass) - 1) {
    static const char SET[] = "abcdefghjkmnpqrstuvwxyz23456789-";     // 32: no bias, nothing that looks alike
    char made[sizeof(wifi_pass)];
    for (size_t i = 0; i < sizeof(made) - 1; i++) made[i] = SET[esp_random() & 31];
    made[sizeof(made) - 1] = 0;
    if (p.putString("pass", made) == 0) { p.end(); return false; }
    s = made;
  }
  p.end();
  strlcpy(wifi_pass, s.c_str(), sizeof(wifi_pass));
  return true;
}

static void wifi_disconnected(arduino_event_id_t, arduino_event_info_t info) {
  wifi_reason = info.wifi_sta_disconnected.reason;
  wifi_fails = wifi_fails + 1;
}

static bool wifi_prepare() {
  static bool once = false;
  if (!once) {
    once = true;
    uint8_t mac[6];
    esp_efuse_mac_get_default(mac);
    snprintf(wifi_ssid, sizeof(wifi_ssid), "AstonGauge-%02X%02X", mac[4], mac[5]);
    WiFi.persistent(false);                       // the library keeps nothing in flash
    WiFi.setHostname(wifi_ssid);                  // its name in the home router's list
    WiFi.onEvent(wifi_disconnected, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  }
  return wifi_pass[0] || (WiFi.mode(WIFI_STA) && wifi_load_password());
}

static void wifi_radio_off() {
  WiFi.softAPdisconnect(true);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

static const char *wifi_reason_text(uint8_t r) {
  switch (r) {
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD: return "not found";
    case WIFI_REASON_AUTH_EXPIRE:
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_MIC_FAILURE:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:             return "wrong password";
    default:                                        return "no connection";
  }
}

static bool wifi_join(const WifiHome &h) {
  wifi_reason = 0;
  wifi_fails = 0;
  if (!WiFi.mode(WIFI_STA)) return false;
  WiFi.setSleep(false);                           // no naps: answers come at once
  WiFi.setAutoReconnect(true);
  WiFi.begin(h.ssid, h.pass[0] ? h.pass : NULL);
  const uint32_t t0 = millis();
  while (wifi_want && !wifi_changed && millis() - t0 < WIFI_JOIN_MS) {
    if (WiFi.status() == WL_CONNECTED) {
      wifi_ip = WiFi.localIP();
      wifi_why = "";
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  wifi_why = wifi_reason_text(wifi_reason);
  return false;
}

static bool wifi_host() {
  if (!WiFi.mode(WIFI_AP) || !WiFi.softAP(wifi_ssid, wifi_pass, 1, 0, 2, false, WIFI_AUTH_WPA2_PSK)) return false;
  wifi_ip = WiFi.softAPIP();
  return true;
}

// Is the home network around? The gauge's own stays up meanwhile (a second or two).
static bool wifi_look(const WifiHome &h) {
  const int n = WiFi.scanNetworks(false, true, false, 120, 0, h.ssid);
  WiFi.scanDelete();
  WiFi.mode(WIFI_AP);
  return n > 0;
}

static uint32_t wifi_looked = 0;                  // when the home network was last tried or looked for

static void wifi_bring_up() {
  wifi_state = WIFI_T_STARTING;
  wifi_at_home = false;
  wifi_why = "";
  const WifiHome h = wifi_home_get();
  bool up = wifi_prepare();
  if (up && h.use) {
    if (wifi_join(h)) {
      wifi_at_home = true;
      wifi_state = WIFI_T_ON;
      Serial.printf("[wifi] joined the home network, address %s\n", IPAddress(wifi_ip).toString().c_str());
      return;
    }
    wifi_radio_off();
    if (!wifi_want || wifi_changed) { wifi_state = WIFI_T_OFF; return; }   // no longer asked for
    Serial.printf("[wifi] home network: %s\n", wifi_why);
  }
  if (up && wifi_host()) {
    wifi_looked = millis();
    wifi_state = WIFI_T_ON;
    Serial.printf("[wifi] on: network %s\n", wifi_ssid);
    return;
  }
  wifi_radio_off();
  wifi_want = false;
  wifi_state = WIFI_T_FAILED;
  Serial.printf("[wifi] could not start (internal RAM free %u, largest block %u)\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

static void wifi_take_down() {
  wifi_state = WIFI_T_STOPPING;
  wifi_radio_off();
  wifi_state = WIFI_T_OFF;
}

// While it's on: the home network lost, or back
static void wifi_watch() {
  static uint32_t lost = 0;
  const uint32_t now = millis();
  if (wifi_at_home) {
    if (WiFi.status() == WL_CONNECTED) { lost = 0; wifi_ip = WiFi.localIP(); return; }
    if (!lost) lost = now ? now : 1;
    if (now - lost < WIFI_LOST_MS) return;        // the library is joining again by itself
    lost = 0;
    Serial.println("[wifi] lost the home network");
    wifi_take_down();
    return;
  }
  lost = 0;
  const WifiHome h = wifi_home_get();
  if (!h.use || WiFi.softAPgetStationNum()) return;
  if (now - wifi_looked < (strcmp(wifi_why, "not found") ? WIFI_LOOK_AGAIN_MS : WIFI_LOOK_MS)) return;
  const bool there = wifi_look(h);
  wifi_looked = millis();
  if (there && !WiFi.softAPgetStationNum()) wifi_take_down();              // and up again, at home
}

static void wifi_task(void *arg) {
  for (;;) {
    const bool apply = wifi_changed && millis() - wifi_changed_ms >= WIFI_APPLY_MS;
    if (wifi_state == WIFI_T_ON && (!wifi_want || apply)) {
      wifi_take_down();
      if (!wifi_want) Serial.println("[wifi] off");
    }
    if (apply) wifi_changed = false;
    if (wifi_want && !wifi_changed && wifi_state != WIFI_T_ON) wifi_bring_up();
    if (wifi_state == WIFI_T_ON) wifi_watch();
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wifi_want ? 200 : 1000));
  }
}

static void wifi_ip_text(char out[16]) {
  const uint32_t a = wifi_ip;
  snprintf(out, 16, "%u.%u.%u.%u", (unsigned)(a & 255), (unsigned)(a >> 8 & 255), (unsigned)(a >> 16 & 255), (unsigned)(a >> 24));
}

// on and off come from Bridge.h
void cmd_wifi(char *a, char *rest, Print &out) {
  if (a && (!strcmp(a, "on") || !strcmp(a, "off"))) {
    const bool on = !strcmp(a, "on");
    if (on && !wifi_task_handle) {
      wifi_home_load();
      if (xTaskCreatePinnedToCore(wifi_task, "WiFi", 6144, NULL, 1, &wifi_task_handle, 0) != pdPASS) {
        wifi_task_handle = NULL;
        out.println("wifi: not enough memory for its task");
        return;
      }
    }
    wifi_want = on;
    if (wifi_task_handle) xTaskNotifyGive(wifi_task_handle);
    out.println(on ? "wifi: starting ('wifi' shows the network in a few seconds)" : "wifi: turning off");
    return;
  }
  if (!wifi_task_handle) wifi_home_load();        // off since the start: nobody has read them yet
  if (wifi_home_cmd(a, rest, out)) return;
  const bool json = a && !strcmp(a, "json");
  if (a && !json) { out.println("wifi [json|on|off|home [\"<name>\" \"<password>\"]|own|forget]"); return; }
  WifiNow n = {};
  const uint8_t state = wifi_state;
  n.state = WIFI_STATE_NAMES[state];
  n.on = state == WIFI_T_ON;
  n.at_home = wifi_at_home;
  n.own = wifi_ssid;
  n.pass = wifi_pass;
  n.why = wifi_why;
  n.hide_pass = n.at_home && ccOverWifi();
  wifi_ip_text(n.ip);
  if (n.on && n.at_home) n.rssi = WiFi.RSSI();
  else if (n.on) n.clients = WiFi.softAPgetStationNum();
  wifi_print(out, n, json);
}
