// Gauge preview (sim/): runs the gauge's own sketch (setup, loop, tasks, CAN decoding, screens) in the browser.
//
// Time is simulated: millis() is sim_ms, advanced by the page (sim_advance). Each FreeRTOS task, and the Arduino
// loop task, is an Emscripten fiber; the scheduler runs, every simulated millisecond, each task that is ready,
// until it blocks again (vTaskDelay, twai_receive, ulTaskNotifyTake). Nothing preempts, so mutexes never contend.
//
// The page talks to it through the sim_* functions at the end (exported, called from JavaScript).
#include <emscripten.h>
#include <emscripten/fiber.h>
#include <map>
#include <string>
#include <vector>
#include <deque>
#include <Arduino.h>
#include <Preferences.h>
#include "driver/twai.h"
#include "LVGL_Driver.h"
#include "lvgl_private.h"   // lv_draw_buf_handlers_t fields

void setup(void);
void loop(void);
void command(char *line, Print &out);   // the sketch's console commands
extern volatile bool cc_ota_active, cc_ota_restarting;
extern volatile uint8_t cc_ota_pct;

// ---- clock -----------------------------------------------------------------------------------------------------
static uint32_t sim_ms = 0;
uint32_t millis(void) { return sim_ms; }
uint32_t micros(void) { return sim_ms * 1000u; }

// ---- scheduler -------------------------------------------------------------------------------------------------
enum Wait { RUNNABLE, DELAY, QUEUE, NOTIFY, FOREVER, DEAD };

struct SimTask {
  emscripten_fiber_t fiber;
  TaskFunction_t fn;
  void *arg;
  const char *name;
  Wait wait;
  uint32_t wake;          // sim_ms to wake at (DELAY, and the timeout of QUEUE / NOTIFY)
  uint32_t notify;        // xTaskNotifyGive count
  bool timed_out;
  std::vector<uint8_t> cstack, astack;
};

static emscripten_fiber_t sched_fiber;
static std::vector<uint8_t> sched_astack(64 * 1024);
static std::vector<SimTask *> tasks;
static SimTask *current = nullptr;
static bool restart_requested = false;

static void block(Wait w, TickType_t ticks) {
  SimTask *t = current;
  t->wait = w;
  t->timed_out = false;
  if (ticks == portMAX_DELAY) t->wake = 0xFFFFFFFFu;
  else t->wake = sim_ms + (ticks ? ticks : 1);   // never wake in the same millisecond (no busy loops)
  emscripten_fiber_swap(&t->fiber, &sched_fiber);
}

extern "C" void sim_task_entry(void *p) {
  SimTask *t = (SimTask *)p;
  t->fn(t->arg);                    // indirect call: instrumented through ASYNCIFY_ADD (sim/build.py)
  t->wait = DEAD;
  emscripten_fiber_swap(&t->fiber, &sched_fiber);
}

static void main_task(void *) {
  setup();
  for (;;) loop();
}

static SimTask *new_task(TaskFunction_t fn, void *arg, const char *name, size_t cstack) {
  SimTask *t = new SimTask();
  t->fn = fn; t->arg = arg; t->name = name;
  t->wait = RUNNABLE; t->wake = 0; t->notify = 0; t->timed_out = false;
  t->cstack.resize(cstack);
  t->astack.resize(32 * 1024);
  emscripten_fiber_init(&t->fiber, sim_task_entry, t, t->cstack.data(), t->cstack.size(),
                        t->astack.data(), t->astack.size());
  tasks.push_back(t);
  return t;
}

static std::deque<twai_message_t> rxq;
static const size_t RXQ_LEN = 64;   // canbus_init(): rx_queue_len = 64

static bool ready(SimTask *t) {
  switch (t->wait) {
    case RUNNABLE: return true;
    case DELAY:    return sim_ms >= t->wake;
    case QUEUE:    if (!rxq.empty()) return true; if (sim_ms >= t->wake) { t->timed_out = true; return true; } return false;
    case NOTIFY:   if (t->notify) return true; if (sim_ms >= t->wake) { t->timed_out = true; return true; } return false;
    default:       return false;
  }
}

static void run_ready(void) {
  for (int pass = 0; pass < 50; pass++) {
    bool ran = false;
    for (size_t i = 0; i < tasks.size(); i++) {
      SimTask *t = tasks[i];
      if (restart_requested) return;
      if (!ready(t)) continue;
      t->wait = RUNNABLE;
      current = t;
      emscripten_fiber_swap(&sched_fiber, &t->fiber);
      current = nullptr;
      ran = true;
    }
    if (!ran) return;
  }
}

// FreeRTOS ---------------------------------------------------------------------------------------------------------
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack, void *arg,
                                   UBaseType_t, TaskHandle_t *handle, BaseType_t) {
  SimTask *t = new_task(fn, arg, name, stack < 32768 ? 65536 : stack * 4);
  if (handle) *handle = t;
  return pdPASS;
}
void vTaskDelay(TickType_t ticks) { block(DELAY, ticks); }
void delay(uint32_t ms) { block(DELAY, ms); }
void vTaskDelete(TaskHandle_t t) {
  if (t && t != current) { t->wait = DEAD; return; }
  current->wait = DEAD;
  emscripten_fiber_swap(&current->fiber, &sched_fiber);
}
void xTaskNotifyGive(TaskHandle_t t) { if (t) t->notify++; }
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks) {
  if (!current->notify && ticks) block(NOTIFY, ticks);
  uint32_t n = current->notify;
  if (n) current->notify = clear ? 0 : n - 1;
  return n;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void) { static int m; return &m; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t, TickType_t) { return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t) { return pdTRUE; }

// ---- Arduino / ESP ----------------------------------------------------------------------------------------------
HardwareSerial Serial;
EspClass ESP;
static std::string serial_out, serial_in;

int HardwareSerial::available(void) { return (int)serial_in.size(); }
int HardwareSerial::read(void) {
  if (serial_in.empty()) return -1;
  int c = (uint8_t)serial_in[0];
  serial_in.erase(0, 1);
  return c;
}
size_t HardwareSerial::write(uint8_t c) {
  if (c != '\r') serial_out.push_back((char)c);
  if (serial_out.size() > 200000) serial_out.erase(0, 100000);
  return 1;
}
void EspClass::restart(void) {
  restart_requested = true;
  for (;;) block(FOREVER, portMAX_DELAY);    // the page starts a fresh gauge
}
void enableLoopWDT(void) {}
esp_reset_reason_t esp_reset_reason(void) { return 1; }   // ESP_RST_POWERON
const char *esp_err_to_name(esp_err_t e) { return e == ESP_OK ? "ESP_OK" : e == ESP_ERR_TIMEOUT ? "ESP_ERR_TIMEOUT" : "ESP_FAIL"; }

// ---- NVS --------------------------------------------------------------------------------------------------------
static std::map<std::string, std::string> nvs;   // "namespace/key" -> "u:123", "c:4", "f:1.5"

bool Preferences::begin(const char *ns, bool) { snprintf(ns_, sizeof ns_, "%s", ns); return true; }
static std::string nvs_key(const char *ns, const char *key) { return std::string(ns) + "/" + key; }
static const char *nvs_get(const char *ns, const char *key, char type) {
  auto it = nvs.find(nvs_key(ns, key));
  if (it == nvs.end() || it->second.size() < 2 || it->second[0] != type) return nullptr;
  return it->second.c_str() + 2;
}
static void nvs_put(const char *ns, const char *key, char type, const char *v) {
  nvs[nvs_key(ns, key)] = std::string(1, type) + ":" + v;
}
uint32_t Preferences::getUInt(const char *key, uint32_t def) { const char *v = nvs_get(ns_, key, 'u'); return v ? (uint32_t)strtoul(v, 0, 10) : def; }
size_t Preferences::putUInt(const char *key, uint32_t v) { char b[16]; snprintf(b, sizeof b, "%u", v); nvs_put(ns_, key, 'u', b); return 4; }
uint8_t Preferences::getUChar(const char *key, uint8_t def) { const char *v = nvs_get(ns_, key, 'c'); return v ? (uint8_t)atoi(v) : def; }
size_t Preferences::putUChar(const char *key, uint8_t v) { char b[8]; snprintf(b, sizeof b, "%u", v); nvs_put(ns_, key, 'c', b); return 1; }
float Preferences::getFloat(const char *key, float def) { const char *v = nvs_get(ns_, key, 'f'); return v ? strtof(v, 0) : def; }
size_t Preferences::putFloat(const char *key, float v) { char b[32]; snprintf(b, sizeof b, "%.9g", v); nvs_put(ns_, key, 'f', b); return 4; }
// Strings: one line in the dump, so newline and backslash are escaped (\n, \\)
size_t Preferences::getString(const char *key, char *buf, size_t maxLen) {
  const char *v = nvs_get(ns_, key, 's');
  if (!v || !maxLen) return 0;
  size_t n = 0;
  for (; *v && n + 1 < maxLen; v++) {
    char c = *v;
    if (c == '\\' && v[1]) { v++; c = *v == 'n' ? '\n' : *v; }
    buf[n++] = c;
  }
  buf[n] = 0;
  return n + 1;   // As on the ESP32: the length with the terminating 0
}
size_t Preferences::putString(const char *key, const char *v) {
  std::string e;
  for (const char *p = v; *p; p++) {
    if (*p == '\n') e += "\\n"; else if (*p == '\\') e += "\\\\"; else e += *p;
  }
  nvs_put(ns_, key, 's', e.c_str());
  return strlen(v);
}
bool Preferences::remove(const char *key) { return nvs.erase(nvs_key(ns_, key)) > 0; }

// ---- CAN --------------------------------------------------------------------------------------------------------
static bool can_installed = false;
static uint32_t pending_alerts = 0;

bool canbus_init() {
  can_installed = true;
  rxq.clear();
  Serial.println("TWAI driver installed.");
  Serial.println("TWAI driver started. Listening for messages...");
  Serial.printf("Flushed %lu stale CAN messages after init\n", 0ul);
  return true;
}
esp_err_t twai_read_alerts(uint32_t *alerts, TickType_t) { *alerts = pending_alerts; pending_alerts = 0; return ESP_OK; }
esp_err_t twai_receive(twai_message_t *m, TickType_t ticks) {
  if (rxq.empty()) {
    if (!ticks) return ESP_ERR_TIMEOUT;
    block(QUEUE, ticks);
    if (rxq.empty()) return ESP_ERR_TIMEOUT;
  }
  *m = rxq.front();
  rxq.pop_front();
  return ESP_OK;
}
esp_err_t twai_transmit(const twai_message_t *, TickType_t) { return ESP_OK; }
esp_err_t twai_initiate_recovery(void) { return ESP_OK; }
esp_err_t twai_start(void) { return ESP_OK; }

// ---- I2C expander (TCA9554 P5-P8 buttons) ------------------------------------------------------------------------
static uint8_t tca_inputs = 0xFF;   // pulled high; a button pulls its pin low
void i2c_init(void) {}
bool i2c_scan_address(uint8_t a) { return a == TCA9554_ADDRESS; }
bool i2c_read(uint8_t a, uint8_t reg, uint8_t *d, uint32_t n) {
  if (a != TCA9554_ADDRESS || !n) return false;
  d[0] = reg == TCA9554_INPUT_REG ? tca_inputs : 0;
  return true;
}
bool i2c_write(uint8_t, uint8_t, const uint8_t *, uint32_t) { return true; }
void set_exio(uint8_t, uint8_t) {}
void tca9554pwr_init(uint8_t) {}

// ---- display ----------------------------------------------------------------------------------------------------
static const int W = 960, H = 240;
static uint8_t fb[W * H * 4];          // RGBA for the page's canvas
static uint32_t fb_serial = 0;         // counts flushes, so the page redraws only after a change
static uint8_t backlight = 0;
static lv_color_t *draw_buf = nullptr;
static uint32_t frames = 0;

void lcd_init(void) {}
void set_backlight(uint8_t light) { backlight = light > 100 ? 100 : light; }

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px) {
  const int32_t w = lv_area_get_width(area), h = lv_area_get_height(area);
  const int32_t stride = lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_RGB565) / 2;
  const uint16_t *src = (const uint16_t *)px;
  for (int32_t y = 0; y < h; y++) {
    int32_t yy = area->y1 + y;
    if (yy < 0 || yy >= H) continue;
    for (int32_t x = 0; x < w; x++) {
      int32_t xx = area->x1 + x;
      if (xx < 0 || xx >= W) continue;
      uint16_t c = src[y * stride + x];
      uint8_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;   // RGB565, as the panel shows it
      uint8_t *d = &fb[(yy * W + xx) * 4];
      d[0] = (r << 3) | (r >> 2); d[1] = (g << 2) | (g >> 4); d[2] = (b << 3) | (b >> 2); d[3] = 255;
    }
  }
  fb_serial++;
  lv_display_flush_ready(disp);
}

static void *buf_malloc(size_t size, lv_color_format_t) { return malloc(size + LV_DRAW_BUF_ALIGN - 1); }
static void buf_free(void *p) { free(p); }
static void refr_cb(lv_event_t *) { frames++; }

void lvgl_init(void) {
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });
  lv_draw_buf_handlers_t *h = lv_draw_buf_get_handlers();
  h->buf_malloc_cb = buf_malloc;     // the gauge puts layer buffers in PSRAM, outside LVGL's 64 KB pool
  h->buf_free_cb = buf_free;
  const size_t bytes = W * H * 2 / 5;   // BUFFER_FACTOR 5
  draw_buf = (lv_color_t *)aligned_alloc(32, bytes);
  lv_display_t *d = lv_display_create(W, H);
  lv_display_set_buffers(d, draw_buf, NULL, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, flush_cb);
  lv_display_add_event_cb(d, refr_cb, LV_EVENT_RENDER_READY, NULL);
}
void lvgl_take_render_stats(uint32_t *f, uint32_t *avg, uint32_t *mx) { *f = frames; *avg = 0; *mx = 0; frames = 0; }

// ---- the page's interface ---------------------------------------------------------------------------------------
class StringPrint : public Print {
public:
  std::string s;
  size_t write(uint8_t c) override { if (c != '\r') s.push_back((char)c); return 1; }
  using Print::write;
};
static std::string out_buf;   // result of the last sim_command / sim_serial_take / sim_prefs_dump
static uint32_t want_ms = 0;
static bool started = false;

extern "C" {

EMSCRIPTEN_KEEPALIVE void sim_start(void) {
  if (started) return;
  started = true;
  emscripten_fiber_init_from_current_context(&sched_fiber, sched_astack.data(), sched_astack.size());
  new_task(main_task, nullptr, "loopTask", 1024 * 1024);
}

EMSCRIPTEN_KEEPALIVE void sim_set_advance(uint32_t ms) { want_ms = ms; }

// Runs the gauge for sim_set_advance() milliseconds. (No arguments or result: Emscripten's fiber switching can't
// carry them through an exported function.)
EMSCRIPTEN_KEEPALIVE void sim_advance(void) {
  uint32_t n = want_ms;
  for (uint32_t i = 0; i < n && !restart_requested; i++) {
    sim_ms++;
    run_ready();
  }
}

EMSCRIPTEN_KEEPALIVE uint32_t sim_millis(void) { return sim_ms; }
EMSCRIPTEN_KEEPALIVE int sim_restart_requested(void) { return restart_requested; }
EMSCRIPTEN_KEEPALIVE uint8_t *sim_fb(void) { return fb; }
EMSCRIPTEN_KEEPALIVE uint32_t sim_fb_serial(void) { return fb_serial; }
EMSCRIPTEN_KEEPALIVE int sim_backlight(void) { return backlight; }

// One CAN frame from the bus (dropped while the driver isn't installed yet, as on the gauge; counted as an
// overflow if the 64-frame queue is full)
EMSCRIPTEN_KEEPALIVE void sim_can_rx(uint32_t id, int ext, int len, uint32_t lo, uint32_t hi) {
  if (!can_installed) return;
  if (rxq.size() >= RXQ_LEN) { pending_alerts |= TWAI_ALERT_RX_QUEUE_FULL; return; }
  twai_message_t m = {};
  m.identifier = id;
  m.extd = ext ? 1 : 0;
  m.data_length_code = (uint8_t)(len > 8 ? 8 : len);
  for (int i = 0; i < 4; i++) { m.data[i] = (lo >> (8 * i)) & 0xFF; m.data[4 + i] = (hi >> (8 * i)) & 0xFF; }
  rxq.push_back(m);
}

// TCA9554 inputs P5-P8 (bit 4 = P5 ... bit 7 = P8): 1 = pressed (pulls the pin low)
EMSCRIPTEN_KEEPALIVE void sim_set_buttons(int pressed) { tca_inputs = (uint8_t)~((pressed & 0xF0)); }

EMSCRIPTEN_KEEPALIVE void sim_set_ota(int active, int pct, int restarting) {
  cc_ota_active = active; cc_ota_pct = (uint8_t)pct; cc_ota_restarting = restarting;
}

// A console line, as typed on the USB console (runs in the gauge's loop)
EMSCRIPTEN_KEEPALIVE void sim_serial_input(const char *line) { serial_in += line; serial_in += "\n"; }
// Console output since the last call
EMSCRIPTEN_KEEPALIVE const char *sim_serial_take(void) { out_buf.swap(serial_out); serial_out.clear(); return out_buf.c_str(); }

// A console command answered at once (for "status json" and settings). Not "restart": the page does that.
EMSCRIPTEN_KEEPALIVE const char *sim_command(const char *line) {
  StringPrint p;
  std::string l(line);
  if (l.rfind("restart", 0) == 0) { out_buf = "use the page's Restart button\n"; return out_buf.c_str(); }
  std::vector<char> buf(l.begin(), l.end());
  buf.push_back(0);
  command(buf.data(), p);
  out_buf = p.s;
  return out_buf.c_str();
}

// NVS as text lines "namespace/key=t:value", to keep it across restarts of the preview
EMSCRIPTEN_KEEPALIVE const char *sim_prefs_dump(void) {
  out_buf.clear();
  for (auto &kv : nvs) out_buf += kv.first + "=" + kv.second + "\n";
  return out_buf.c_str();
}
EMSCRIPTEN_KEEPALIVE void sim_prefs_load(const char *text) {
  nvs.clear();
  std::string s(text), line;
  size_t a = 0;
  while (a < s.size()) {
    size_t b = s.find('\n', a);
    if (b == std::string::npos) b = s.size();
    line = s.substr(a, b - a);
    size_t eq = line.find('=');
    if (eq != std::string::npos) nvs[line.substr(0, eq)] = line.substr(eq + 1);
    a = b + 1;
  }
}

}  // extern "C"
