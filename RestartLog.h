// ---------------------------------------------------------------------------
// Restart log: why the gauge last started, and what was going on before
// ---------------------------------------------------------------------------
// While it runs, the gauge notes how long it has run, the car's battery voltage (from the ECU, 0x649), the speed and
// whether the Wi-Fi is on: every second in RTC memory, which a reset leaves alone, and in flash every 10 s in the
// first minute, then once a minute. At the
// next start those notes and the chip's reset reason become an entry in the log (the last RL_MAX, in flash).
//
// The RTC notes are gone when the power was really off, so after a brownout they tell a short one (still there: a dip in
// the supply, but also the key off for a few seconds) from a longer one (gone, then the flash's notes count: up to a
// minute old).
//
// Console: restarts | restarts clear. Included from the sketch.
#pragma once
#include <Preferences.h>
#include <esp_heap_caps.h>

static const int      RL_MAX  = 12;
static const uint32_t RL_MAGIC = 0x524C4F47;
static const uint32_t RL_SAVE_S = 60;
static const size_t   RL_TEXT  = RL_MAX * 64;      // the log as text, in PSRAM while it is read or written

struct RlNotes {                                   // tenths of a volt; 0 = the ECU's voltage never came
  uint32_t up;                                     // seconds
  uint16_t batt, low;                              // the last voltage, and the lowest in the last one to two minutes
  uint16_t mph;
  uint8_t  wifi;
  char     fw[16];
};
struct RlEntry { uint8_t reason, dip; RlNotes n; };   // dip: the RTC notes were still there

static RTC_NOINIT_ATTR struct { uint32_t magic; RlNotes n; uint32_t sum; } rl_rtc;
static RlNotes      rl_now = {};                   // rl_mux
static uint16_t     rl_low_before = 0, rl_low_now = 0;
static portMUX_TYPE rl_mux = portMUX_INITIALIZER_UNLOCKED;
static RlEntry      rl_log[RL_MAX];                // newest first; written in setup() and by 'restarts clear'
static int          rl_count = 0;

static uint32_t rl_sum(const RlNotes &n) {
  uint32_t h = 2166136261u;
  const uint8_t *p = (const uint8_t *)&n;
  for (size_t i = 0; i < sizeof(n); i++) h = (h ^ p[i]) * 16777619u;
  return h;
}

// Notes and entries are kept as text: "<up> <battery> <lowest> <mph> <wifi> <firmware>"
static int rl_write(char *out, size_t max, const RlNotes &n) {
  return snprintf(out, max, "%lu %u %u %u %u %s", (unsigned long)n.up, n.batt, n.low, n.mph, n.wifi, n.fw[0] ? n.fw : "?");
}
static bool rl_read(const char *s, RlNotes *n) {
  unsigned long up;
  unsigned b, l, m, w;
  char fw[16];
  if (sscanf(s, "%lu %u %u %u %u %15s", &up, &b, &l, &m, &w, fw) != 6) return false;
  *n = {};
  n->up = up; n->batt = b; n->low = l; n->mph = m; n->wifi = w;
  if (strcmp(fw, "?")) strlcpy(n->fw, fw, sizeof(n->fw));   // "?": there were no notes
  return true;
}

static void rl_store_log(Preferences &p, char *text) {   // text: RL_TEXT bytes to work in
  size_t k = 0;
  text[0] = 0;
  for (int i = 0; i < rl_count; i++) {
    k += snprintf(text + k, RL_TEXT - k, "%u %u ", rl_log[i].reason, rl_log[i].dip);
    k += rl_write(text + k, RL_TEXT - k, rl_log[i].n);
    k += snprintf(text + k, RL_TEXT - k, "\n");
  }
  p.putString("log", text);
}

// setup(), before the tasks: turns the last run's notes into an entry.
void restart_log_begin() {
  RlEntry e = {};
  e.reason = (uint8_t)esp_reset_reason();
  e.dip = rl_rtc.magic == RL_MAGIC && rl_rtc.sum == rl_sum(rl_rtc.n);
  rl_rtc.magic = 0;
  Preferences p;
  if (!p.begin("rlog", false)) return;
  char live[64] = "";
  p.getString("live", live, sizeof(live));
  if (e.dip) e.n = rl_rtc.n;
  else rl_read(live, &e.n);                        // nothing there: the first start with this log, all zero
  e.n.fw[sizeof(e.n.fw) - 1] = 0;
  rl_log[0] = e;
  rl_count = 1;
  char *text = (char *)heap_caps_malloc(RL_TEXT, MALLOC_CAP_SPIRAM);
  if (!text) { p.end(); return; }
  text[0] = 0;
  p.getString("log", text, RL_TEXT);
  char *save = nullptr;
  for (char *l = strtok_r(text, "\n", &save); l && rl_count < RL_MAX; l = strtok_r(nullptr, "\n", &save)) {
    unsigned r, d;
    int at = 0;
    RlEntry o = {};
    if (sscanf(l, "%u %u %n", &r, &d, &at) < 2 || !at || !rl_read(l + at, &o.n)) continue;
    o.reason = r; o.dip = d;
    rl_log[rl_count++] = o;
  }
  rl_store_log(p, text);
  heap_caps_free(text);
  strlcpy(rl_now.fw, FW_VERSION_STR, sizeof(rl_now.fw));
  rl_write(live, sizeof(live), rl_now);            // a start that ends before the first save counts as 0 s, not as the last run
  p.putString("live", live);
  p.end();
}

// Display loop: once a second.
void restart_log_tick(bool wifi_on, uint16_t mph) {
  static uint32_t last = 0;
  const uint32_t up = millis() / 1000;
  if (up == last) return;
  last = up;
  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  const bool fresh = signals[SIG_BATTERY].valid;
  const uint16_t v = fresh ? (uint16_t)signals[SIG_BATTERY].raw : 0;
  xSemaphoreGive(display_data_mutex);
  portENTER_CRITICAL(&rl_mux);
  rl_now.up = up;
  if (v) {
    rl_now.batt = v;
    if (!rl_low_now || v < rl_low_now) rl_low_now = v;
  }
  if (up % 60 == 0) { rl_low_before = rl_low_now; rl_low_now = v; }
  rl_now.low = !rl_low_before || (rl_low_now && rl_low_now < rl_low_before) ? rl_low_now : rl_low_before;
  rl_now.mph = mph;
  rl_now.wifi = wifi_on;
  const RlNotes n = rl_now;
  portEXIT_CRITICAL(&rl_mux);
  rl_rtc.magic = 0;                                // a reset halfway leaves no half-written notes
  rl_rtc.n = n;
  rl_rtc.sum = rl_sum(rl_rtc.n);                   // of the copy: padding bytes needn't be the same
  rl_rtc.magic = RL_MAGIC;
}

// The save task, every 10 s: the notes to flash, each time in the first minute, then once a minute.
void restart_log_save() {
  static uint32_t saved = 0;
  portENTER_CRITICAL(&rl_mux);
  const RlNotes n = rl_now;
  portEXIT_CRITICAL(&rl_mux);
  if (n.up - saved < (n.up < 70 ? 5 : RL_SAVE_S)) return;
  saved = n.up;
  char live[64];
  rl_write(live, sizeof(live), n);
  Preferences p;
  if (!p.begin("rlog", false)) return;
  p.putString("live", live);
  p.end();
}

static const char *rl_reason(const RlEntry &e) {
  switch (e.reason) {
    case ESP_RST_POWERON:  return "power on";
    case ESP_RST_SW:       return "restart (asked)";
    case ESP_RST_PANIC:    return "CRASH";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return "HUNG (watchdog)";
    case ESP_RST_BROWNOUT: return e.dip ? "brownout, short" : "brownout, power off";
    default:               return "other";
  }
}

static void rl_time(char *out, size_t n, uint32_t s) {
  if (s < 60) snprintf(out, n, "%lu s", (unsigned long)s);
  else if (s < 3600) snprintf(out, n, "%lu min", (unsigned long)(s / 60));
  else snprintf(out, n, "%lu h %lu min", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60));
}

// The status screen's left gauge
void restart_log_text(char *out, size_t n) {
  const RlEntry &e = rl_log[0];
  char ran[32], up[24], batt[40];
  rl_time(up, sizeof(up), millis() / 1000);
  if (!e.n.fw[0]) strlcpy(ran, "No earlier notes", sizeof(ran));
  else {
    char t[24];
    rl_time(t, sizeof(t), e.n.up);
    snprintf(ran, sizeof(ran), e.n.up ? "after %s" : "after a few seconds", t);
  }
  if (e.n.batt) snprintf(batt, sizeof(batt), "Battery %u.%u, low %u.%u V", e.n.batt / 10, e.n.batt % 10, e.n.low / 10, e.n.low % 10);
  else strlcpy(batt, "Battery not known", sizeof(batt));
  snprintf(out, n, "Last restart\n%s\n%s\n%s\nRunning %s\nFirmware %s", rl_reason(e), ran, batt, up, FW_VERSION_STR);
}

// Console: restarts | restarts clear
void cmd_restarts(const char *a, Print &out) {
  if (a && !strcmp(a, "clear")) {
    Preferences p;
    char *text = (char *)heap_caps_malloc(RL_TEXT, MALLOC_CAP_SPIRAM);
    const bool ok = text && p.begin("rlog", false);
    if (ok) {
      if (rl_count > 1) rl_count = 1;              // this start's own entry stays
      rl_store_log(p, text);
      p.end();
    }
    heap_caps_free(text);
    if (!ok) { out.println("restarts: could not be cleared"); return; }
    out.println("restarts: cleared, except the last");
    return;
  }
  if (a) { out.println("restarts [clear]"); return; }
  out.println("Restarts, newest first, and the gauge just before each:");
  out.printf("  %-20s %-14s %-9s %-9s %-5s %-6s %s\n", "why", "had run", "battery", "lowest", "mph", "Wi-Fi", "firmware");
  for (int i = 0; i < rl_count; i++) {
    const RlEntry &e = rl_log[i];
    char ran[24], b[12] = "--", l[12] = "--";
    rl_time(ran, sizeof(ran), e.n.up);
    if (!e.n.up) strlcpy(ran, e.n.fw[0] ? "<10 s" : "--", sizeof(ran));
    if (e.n.batt) {
      snprintf(b, sizeof(b), "%u.%u V", e.n.batt / 10, e.n.batt % 10);
      snprintf(l, sizeof(l), "%u.%u V", e.n.low / 10, e.n.low % 10);
    }
    out.printf("  %-20s %-14s %-9s %-9s %-5u %-6s %s\n", rl_reason(e), ran, b, l, e.n.mph, e.n.wifi ? "on" : "off", e.n.fw[0] ? e.n.fw : "?");
  }
  out.println("All of the brownouts and \"power on\" are normal after a key cycle, \"brownout, short\" after one of a few seconds.");
  out.println("If nobody touched the key, a brownout means the gauge's supply dropped.");
}
