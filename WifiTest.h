// ---------------------------------------------------------------------------
// Wi-Fi stability test (prototype)
// ---------------------------------------------------------------------------
// Answers one question: does the display stay clean, and CAN complete, with the radio on?
// 'wifi on' starts a WPA2 access point with a read-only status page; nothing
// here runs (no task, no radio) until the first 'wifi on'. Bridge.h remembers on or off and starts it at boot.
//
// The gauge keeps two sets of measurements, radio off and radio on, so 'wifi' shows them side by side.
//
// Threads: the console only sets wifi_want; the "WiFiTest" task (core 0) starts and stops the radio and
// serves the page, so the display loop never waits on it. The display loop adds a sample every few seconds
// (wifi_test_sample, from report_memory).
// Included from Ultimate_Gauge_Board_AST_Animated_V2.ino. The preview (sim/hw/WifiTest.h) has a stand-in.
#pragma once

#include <WiFi.h>
#include <WebServer.h>
#include <StreamString.h>
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "esp_random.h"

enum WifiState : uint8_t { WIFI_T_OFF, WIFI_T_STARTING, WIFI_T_ON, WIFI_T_STOPPING, WIFI_T_FAILED };
static const char *const WIFI_STATE_NAMES[] = { "off", "starting", "on", "stopping", "failed to start" };

static volatile bool    wifi_want = false;
static volatile uint8_t wifi_state = WIFI_T_OFF;
volatile bool           wifi_redraw = false;      // 'wifi redraw on': redraw the whole screen every pass (display load)
static TaskHandle_t     wifi_task_handle = NULL;
static char             wifi_ssid[24] = "", wifi_pass[13] = "";
static WebServer        wifi_server(80);
static volatile uint32_t wifi_kb_sent = 0;        // By the page's load test, since boot
static volatile uint32_t wifi_rate_kb = 0;        // 'wifi rate': the load test's limit in KB/s, 0 = none

// One set of measurements. Written by the display loop, read by the console and the page: wifi_mux.
struct WifiStats {
  uint32_t samples, ms;
  uint32_t frames, render_max_us, loop_gap_max_ms;
  uint64_t render_total_us;
  uint32_t heap_free_min, heap_block_min;         // Internal RAM
  uint32_t can_rx, can_missed, can_errors;
};
static WifiStats    wifi_stats[2] = {};           // [0] radio off, [1] radio on
static portMUX_TYPE wifi_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool wifi_stats_restart = false;  // 'wifi clear': the next sample only sets the starting point

// CAN frames lost on this side: the driver's queue was full, or the controller's own buffer overran.
static uint32_t wifi_can_missed() {
  return can_initiated ? can_missed_count() : 0;
}

// Display loop, once per report. The render numbers are since the last call.
void wifi_test_sample(uint32_t frames, uint32_t avg_us, uint32_t max_us, uint32_t loop_gap_max_ms) {
  static bool started = false;
  static uint8_t last_state = WIFI_T_OFF;
  static uint32_t last_ms = 0, last_rx = 0, last_missed = 0, last_errors = 0;
  const uint32_t now = millis(), rx = can_rx_total, missed = wifi_can_missed(), errors = can_bus_errors;
  const uint32_t heap_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const uint32_t heap_block = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  const uint8_t state = wifi_state;

  // The first sample only sets the starting point: it covers the boot animation, or time before 'wifi clear'.
  // A period in which the radio was turned on or off counts as "on", so a glitch from the switch shows there.
  const bool skip = !started || wifi_stats_restart;
  wifi_stats_restart = false;
  if (!skip) {
    const bool on = state == WIFI_T_ON || state == WIFI_T_STARTING || state == WIFI_T_STOPPING || state != last_state;
    portENTER_CRITICAL(&wifi_mux);
    WifiStats &s = wifi_stats[on];
    if (!s.samples || heap_free < s.heap_free_min) s.heap_free_min = heap_free;
    if (!s.samples || heap_block < s.heap_block_min) s.heap_block_min = heap_block;
    s.samples++;
    s.ms += now - last_ms;
    s.frames += frames;
    s.render_total_us += (uint64_t)avg_us * frames;
    if (max_us > s.render_max_us) s.render_max_us = max_us;
    if (loop_gap_max_ms > s.loop_gap_max_ms) s.loop_gap_max_ms = loop_gap_max_ms;
    s.can_rx += rx - last_rx;
    s.can_missed += missed >= last_missed ? missed - last_missed : missed;
    s.can_errors += errors - last_errors;
    portEXIT_CRITICAL(&wifi_mux);
  }
  started = true;
  last_state = state;
  last_ms = now; last_rx = rx; last_missed = missed; last_errors = errors;
}

static void wifi_stats_copy(WifiStats out[2]) {
  portENTER_CRITICAL(&wifi_mux);
  out[0] = wifi_stats[0];
  out[1] = wifi_stats[1];
  portEXIT_CRITICAL(&wifi_mux);
}

static const char *wifi_reset_reason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "power on";
    case ESP_RST_SW:       return "restart";
    case ESP_RST_PANIC:    return "CRASH";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return "WATCHDOG (something hung)";
    case ESP_RST_BROWNOUT: return "BROWNOUT (supply voltage dipped)";
    default:               return "other";
  }
}

// ---- the page (read-only) -------------------------------------------------
static const char WIFI_PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Aston Gauge Wi-Fi test</title><style>
body{font:16px system-ui,sans-serif;margin:0 auto;max-width:40rem;padding:1rem;background:#111;color:#eee}
h1{font-size:1.3rem}table{width:100%;border-collapse:collapse}th,td{padding:.45rem .3rem;border-bottom:1px solid #333;text-align:right}
th:first-child,td:first-child{text-align:left}button{font:inherit;padding:.7rem 1rem;margin:1rem 0;border:0;border-radius:.4rem;background:#0a7a5a;color:#fff}
.bad{color:#ff8a80;font-weight:600}#s{color:#aaa}</style></head><body><h1>Aston Gauge Wi-Fi test</h1><p id="s">Loading</p>
<table><thead><tr><th>Measured</th><th>Radio off</th><th>Radio on</th></tr></thead><tbody id="t"></tbody></table>
<button id="b">Start load test</button><p id="l">The load test downloads data from the gauge without stopping, the hardest case for the display.</p>
<script>
const $=i=>document.getElementById(i),wait=ms=>new Promise(r=>setTimeout(r,ms));let load=false,kb=0,t0=0;
const rows=[["Time","s"],["Frames drawn","frames"],["Average render, ms","avg"],["Longest render, ms","max"],["Longest loop gap, ms","gap"],
["Lowest free RAM, KB","free"],["Smallest largest block, KB","block"],["CAN frames","rx"],["CAN frames missed","missed"],["CAN bus errors","errors"]];
async function stats(){const d=await(await fetch("/stats.json",{cache:"no-store",signal:AbortSignal.timeout(5000)})).json();
$("s").textContent=`Firmware ${d.fw}, up ${d.up} s, last start: ${d.reset}`;$("t").replaceChildren(...rows.map(([n,k])=>{const r=document.createElement("tr");
[n,d.off[k],d.on[k]].forEach((v,i)=>{const c=document.createElement("td");c.textContent=v??"--";if(i&&k=="missed"&&v>0)c.className="bad";r.append(c)});return r}))}
$("b").onclick=()=>{load=!load;kb=0;t0=Date.now();$("b").textContent=load?"Stop load test":"Start load test"};
(async()=>{for(;;){try{await stats();if(load){const n=(await(await fetch("/load",{cache:"no-store"})).arrayBuffer()).byteLength;kb+=n/1024;
$("l").textContent=`${Math.round(kb)} KB downloaded, ${Math.round(kb/((Date.now()-t0)/1000))} KB/s`}}catch(e){$("s").textContent="No answer from the gauge, retrying"}
await wait(load?50:1000)}})();
</script></body></html>)HTML";

static void wifi_json_stats(Print &out, const WifiStats &s) {
  if (!s.samples) { out.print("{}"); return; }
  out.printf("{\"s\":%lu,\"frames\":%lu,\"avg\":%.1f,\"max\":%.1f,\"gap\":%lu,\"free\":%lu,\"block\":%lu,\"rx\":%lu,\"missed\":%lu,\"errors\":%lu}",
             (unsigned long)(s.ms / 1000), (unsigned long)s.frames, s.frames ? s.render_total_us / 1000.0 / s.frames : 0.0,
             s.render_max_us / 1000.0, (unsigned long)s.loop_gap_max_ms, (unsigned long)(s.heap_free_min / 1024),
             (unsigned long)(s.heap_block_min / 1024), (unsigned long)s.can_rx, (unsigned long)s.can_missed, (unsigned long)s.can_errors);
}

static void wifi_page_stats() {
  WifiStats s[2];
  wifi_stats_copy(s);
  StreamString out;
  out.printf("{\"fw\":\"%s\",\"up\":%lu,\"reset\":\"%s\",\"off\":", FW_VERSION_STR, millis() / 1000, wifi_reset_reason());
  wifi_json_stats(out, s[0]);
  out.print(",\"on\":");
  wifi_json_stats(out, s[1]);
  out.print("}");
  wifi_server.send(200, "application/json", static_cast<const String &>(out));
}

// 1 MB of filler, as fast as the link takes it, or about 2 s of it at the 'wifi rate' limit.
static void wifi_page_load() {
  static char chunk[1436];
  const uint32_t rate = wifi_rate_kb, start = millis();
  const uint32_t total = rate ? rate * 2048 : 1024 * 1024;
  memset(chunk, 'x', sizeof(chunk));
  wifi_server.setContentLength(total);
  wifi_server.send(200, "application/octet-stream", "");
  for (uint32_t sent = 0; sent < total && wifi_want && wifi_server.client().connected();) {
    const uint32_t n = min((uint32_t)sizeof(chunk), total - sent);
    if (wifi_server.client().write((const uint8_t *)chunk, n) != n) break;
    if (sent / 1024 != (sent + n) / 1024) wifi_kb_sent += (sent + n) / 1024 - sent / 1024;
    sent += n;
    if (rate) {
      const int32_t ahead = (int32_t)((uint64_t)sent * 1000 / 1024 / rate) - (int32_t)(millis() - start);
      if (ahead > 0) vTaskDelay(pdMS_TO_TICKS(ahead));
    }
    if ((sent / n) % 16 == 0) vTaskDelay(1);      // Let the idle task run (its watchdog)
  }
}

// ---- the radio ------------------------------------------------------------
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

static bool wifi_start() {
  uint8_t mac[6];
  esp_efuse_mac_get_default(mac);
  snprintf(wifi_ssid, sizeof(wifi_ssid), "AstonGauge-%02X%02X", mac[4], mac[5]);
  WiFi.persistent(false);                         // Don't write Wi-Fi settings to flash
  if (!wifi_pass[0] && (!WiFi.mode(WIFI_STA) || !wifi_load_password())) return false;
  if (!WiFi.mode(WIFI_AP)) return false;
  if (!WiFi.softAP(wifi_ssid, wifi_pass, 1, 0, 2, false, WIFI_AUTH_WPA2_PSK)) return false;
  wifi_server.begin();
  return true;
}

static void wifi_stop() {
  wifi_server.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
}

static void wifi_task(void *arg) {
  wifi_server.on("/", HTTP_GET, []() { wifi_server.send_P(200, "text/html", WIFI_PAGE); });
  wifi_server.on("/stats.json", HTTP_GET, wifi_page_stats);
  wifi_server.on("/load", HTTP_GET, wifi_page_load);
  wifi_server.onNotFound([]() { wifi_server.send(404, "text/plain", "not found"); });
  for (;;) {
    if (wifi_want && wifi_state != WIFI_T_ON) {
      wifi_state = WIFI_T_STARTING;
      if (wifi_start()) {
        wifi_state = WIFI_T_ON;
        Serial.printf("[wifi] on: network %s, page http://%s/\n", wifi_ssid, WiFi.softAPIP().toString().c_str());
      } else {
        wifi_stop();
        wifi_want = false;
        wifi_state = WIFI_T_FAILED;
        Serial.printf("[wifi] could not start (internal RAM free %u, largest block %u)\n",
                      (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
      }
    } else if (!wifi_want && wifi_state == WIFI_T_ON) {
      wifi_state = WIFI_T_STOPPING;
      wifi_stop();
      wifi_state = WIFI_T_OFF;
      Serial.println("[wifi] off");
    }
    if (wifi_state == WIFI_T_ON) {
      wifi_server.handleClient();
      vTaskDelay(pdMS_TO_TICKS(2));
    } else {
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
  }
}

// ---- console: wifi | wifi on|off | wifi redraw on|off | wifi clear | wifi pclk <MHz> | wifi lines <n> | wifi rate <KB/s>
static void wifi_print_row(Print &out, const char *name, const WifiStats s[2], double (*get)(const WifiStats &), int decimals) {
  out.printf("  %-26s", name);
  for (int i = 0; i < 2; i++) {
    if (s[i].samples) out.printf("%12.*f", decimals, get(s[i])); else out.printf("%12s", "--");
  }
  out.println();
}

void cmd_wifi(char *a, char *rest, Print &out) {
  if (a && (!strcmp(a, "on") || !strcmp(a, "off"))) {
    const bool on = !strcmp(a, "on");
    if (on && !wifi_task_handle &&
        xTaskCreatePinnedToCore(wifi_task, "WiFiTest", 8192, NULL, 1, &wifi_task_handle, 0) != pdPASS) {
      wifi_task_handle = NULL;
      out.println("wifi: not enough memory for its task");
      return;
    }
    wifi_want = on;
    if (wifi_task_handle) xTaskNotifyGive(wifi_task_handle);
    out.println(on ? "wifi: starting ('wifi' shows the network and password in a few seconds)" : "wifi: turning off");
    return;
  }
  if (a && !strcmp(a, "redraw") && rest && (!strcmp(rest, "on") || !strcmp(rest, "off"))) {
    wifi_redraw = !strcmp(rest, "on");
    out.printf("wifi: full-screen redraw %s\n", rest);
    return;
  }
  if (a && !strcmp(a, "clear")) {
    portENTER_CRITICAL(&wifi_mux);
    memset(wifi_stats, 0, sizeof(wifi_stats));
    wifi_stats_restart = true;
    portEXIT_CRITICAL(&wifi_mux);
    out.println("wifi: measurements cleared");
    return;
  }
  if (a && !strcmp(a, "pclk") && rest) {
    if (lcd_set_pclk_mhz(strtoul(rest, nullptr, 10)))
      out.printf("wifi: pixel clock %lu MHz until the restart\n", (unsigned long)lcd_pclk_mhz());
    else out.printf("wifi pclk <%d-%d>\n", LCD_PCLK_MIN_MHZ, LCD_PCLK_MAX_MHZ);
    return;
  }
  if (a && !strcmp(a, "lines") && rest) {
    if (lcd_save_bounce_lines(strtoul(rest, nullptr, 10))) out.println("wifi: saved, used after 'restart'");
    else out.println("wifi lines <10|15|20>");
    return;
  }
  if (a && !strcmp(a, "rate") && rest) {
    const uint32_t v = strtoul(rest, nullptr, 10);
    if (v > 1000) { out.println("wifi rate <1-1000 KB/s, 0 = no limit>"); return; }
    wifi_rate_kb = v;
    out.printf("wifi: load test limit %lu KB/s%s\n", (unsigned long)v, v ? "" : " (none)");
    return;
  }
  if (a) { out.println("wifi [on|off|redraw on|redraw off|clear|pclk <MHz>|lines <n>|rate <KB/s>]"); return; }

  out.printf("Wi-Fi %s", WIFI_STATE_NAMES[wifi_state]);
  if (wifi_state == WIFI_T_ON) {
    out.printf(": network %s, password %s, page http://%s/, %u connected", wifi_ssid, wifi_pass,
               WiFi.softAPIP().toString().c_str(), (unsigned)WiFi.softAPgetStationNum());
  }
  out.printf("\nLast start: %s. Full-screen redraw %s. Load test sent %lu KB\n", wifi_reset_reason(),
             wifi_redraw ? "on" : "off", (unsigned long)wifi_kb_sent);
  out.printf("Pixel clock %lu MHz, %lu bounce lines, load test limit %lu KB/s\n", (unsigned long)lcd_pclk_mhz(),
             (unsigned long)lcd_bounce_lines(), (unsigned long)wifi_rate_kb);
  WifiStats s[2];
  wifi_stats_copy(s);
  out.printf("  %-26s%12s%12s\n", "", "radio off", "radio on");
  wifi_print_row(out, "time, s", s, [](const WifiStats &x) { return x.ms / 1000.0; }, 0);
  wifi_print_row(out, "frames drawn", s, [](const WifiStats &x) { return (double)x.frames; }, 0);
  wifi_print_row(out, "average render, ms", s, [](const WifiStats &x) { return x.frames ? x.render_total_us / 1000.0 / x.frames : 0.0; }, 1);
  wifi_print_row(out, "longest render, ms", s, [](const WifiStats &x) { return x.render_max_us / 1000.0; }, 1);
  wifi_print_row(out, "longest loop gap, ms", s, [](const WifiStats &x) { return (double)x.loop_gap_max_ms; }, 0);
  wifi_print_row(out, "lowest free RAM, KB", s, [](const WifiStats &x) { return x.heap_free_min / 1024.0; }, 0);
  wifi_print_row(out, "smallest largest block, KB", s, [](const WifiStats &x) { return x.heap_block_min / 1024.0; }, 0);
  wifi_print_row(out, "CAN frames", s, [](const WifiStats &x) { return (double)x.can_rx; }, 0);
  wifi_print_row(out, "CAN frames missed", s, [](const WifiStats &x) { return (double)x.can_missed; }, 0);
  wifi_print_row(out, "CAN bus errors", s, [](const WifiStats &x) { return (double)x.can_errors; }, 0);
}
