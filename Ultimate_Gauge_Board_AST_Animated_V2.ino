#include <Arduino.h>
#include <Preferences.h>
#include "GaugeBoard.h"
#include "CANBus_Driver.h"
#include "LVGL_Driver.h"
#include "Screens.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// Firmware version. The tag lets an updater check that an image is gauge firmware and read its version
// (AstoCAN Config app, over CAN: CanConf.h).
#define FW_VERSION_STR "1.8.0-dev5"
extern "C" __attribute__((used)) const char FW_TAG[] = "ASTONGAUGE-FW:AstonGauge:" FW_VERSION_STR ":";
#if GAUGE_BOARD != GAUGE_BOARD_ORIGINAL
extern "C" __attribute__((used)) const char HW_TAG[] = "ASTONGAUGE-HW:" BOARD_HW_ID ":";   // which board it's for (CanConf.h)
#endif

// ============================================================================
// GLOBAL VARIABLES AND CONFIGURATION
// ============================================================================

// Preferences object for persistent storage
Preferences preferences;

// CAN bus / watchdog state (written and read on different cores)
volatile bool can_initiated = false;
uint32_t loop_gap_max_ms = 0;   // Longest time between two loop() passes since the last report. Main loop only.
volatile uint32_t can_rx_total = 0, can_bus_errors = 0;   // Since boot, for "status"
#define CAN_INIT_RETRY_MS 5000

// Buttons (GaugeBoard.h)
uint8_t buttons_last = 0;           // BTN_... bits held down at the last check
unsigned long last_button_check = 0;
#define BRIDGE_HOLD_MS 5000         // Hold Next this long: the Wi-Fi on or off. Prev or Trip switch: the status screen
#define BUTTON_CHECK_INTERVAL_MS 50

// A button held BRIDGE_HOLD_MS, once per press
struct Hold {
  unsigned long since = 0;          // 0: not held, or its hold is used up
  void press(unsigned long now) { since = now ? now : 1; }
  bool held(bool down, unsigned long now) {
    if (!down) since = 0;
    if (!since || now - since < BRIDGE_HOLD_MS) return false;
    since = 0;
    return true;
  }
};
// A Next or Prev button: the press changes the screen, a hold goes back to the screen the press left
struct ScreenKey { Hold hold; uint8_t from = 0; };

// Status Icon Control
// millis() each status was last seen active on CAN (0 = never); icon shows within ICON_TIMEOUT_MS
volatile unsigned long last_tcs_time = 0;
volatile unsigned long last_launch_time = 0;
volatile unsigned long last_two_step_time = 0;
volatile unsigned long last_logging_time = 0;
volatile unsigned long last_exhaust_bypass_time = 0;
unsigned long main_screen_loaded_time = 0; // 0 = still on boot screen
#define ICON_STARTUP_SHOW_MS 2000  // Show all icons for 2s after the main screen loads
#define WIFI_START_MS (ICON_STARTUP_SHOW_MS + 2000)  // The radio's start is a burst of work: not while the icons go away
#define ICON_TIMEOUT_MS 500  // Hide icons after 500ms of no CAN data

// Headlight dimming (from the Aston CAN BCM, 0x6F1 BodyLightingStatus)
// Headlamp_Dip_On (B0 bit 1) = dipped headlamps powered. The BCM sends 0x6F1 every 100 ms and on change.
// Day and night brightness are settings (cfg.bl_day / cfg.bl_night, below).
#define LIGHTING_TIMEOUT_MS    1000 // No 0x6F1 for this long = back to day brightness
volatile bool headlights_on = false;
volatile unsigned long last_lighting_time = 0;
volatile uint8_t backlight_pct = 0;   // What set_backlight() was last given (for "status")
bool ecu_warning_shown = false;         // The ECU's warning text is on the main screen. Main loop only
volatile bool backlight_dirty = false; // A brightness setting changed: apply it even if day/night didn't

// ECU Warning state (from 0x64C)
volatile uint8_t ecu_warning_flags = 0; // Bitmask of active warnings
volatile unsigned long last_warning_time = 0;
#define WARNING_TIMEOUT_MS 500 // Clear warning after 500ms of no updates

// Warning flag bit positions
#define WARN_FUEL_PRESSURE    (1 << 0)
#define WARN_CRANKCASE_PRESS  (1 << 1)
#define WARN_OIL_PRESSURE     (1 << 2)
#define WARN_OIL_TEMP         (1 << 3)
#define WARN_ENGINE_SPEED     (1 << 4)
#define WARN_COOLANT_PRESSURE (1 << 5)
#define WARN_COOLANT_TEMP     (1 << 6)
#define WARN_KNOCK            (1 << 7)

// ============================================================================
// CAN DATA STRUCTURES
// ============================================================================

// Every value shown on a gauge. Raw values are stored as received from the M1 ECU (pre-scaling),
// sign-extended for signed signals.
enum SignalId {
  SIG_COOLANT_TEMP,   // 0x649 B0,    x1 -40 offset → °C
  SIG_OIL_PRESS,      // 0x644 B6-7,  x0.1 kPa
  SIG_LAMBDA_B1,      // 0x651 B2,    x0.01 LA
  SIG_LAMBDA_B2,      // 0x651 B3,    x0.01 LA
  SIG_MAP,            // 0x640 B2-3,  x0.1 kPa absolute
  SIG_SPEED,          // 0x659 B4-5,  x0.1 km/h
  SIG_FUEL_PRESS,     // 0x641 B4-5,  x0.1 kPa
  SIG_INJ_DUTY,       // 0x641 B6,    x1 %
  SIG_ETHANOL,        // 0x670 B5,    x1 %
  SIG_BATTERY,        // 0x649 B5,    x0.1 V
  SIG_CRUISE_ENABLE,  // 0x661 B0 bits 7-6: 0 = Disabled, 1 = Cruise Control, 2 = Speed Limit
  SIG_CRUISE_ON,      // 0x661 B0 bit 5:    1 = cruise engaged
  SIG_CRUISE_SET_SPEED, // 0x661 Cruise_Speed_Display (12 bits), x0.1 km/h
  SIG_OIL_TEMP,       // 0x649 B1,    x1 -40 offset → °C
  SIG_IAT,            // 0x640 B4-5,  signed x0.1 °C
  SIG_GEARBOX_TEMP,   // 0x64F B4,    x1 -40 offset → °C
  SIG_FUEL_TEMP,      // 0x649 B2,    x1 -40 offset → °C
  SIG_IGN_TIMING,     // 0x642 B4-5,  signed x0.1 °
  SIG_KNOCK_RETARD,   // Worst cylinder's Ignition_Cyl_N_Trim_Knock (0x64B), x0.1 °
  SIG_COUNT
};

// Live state of one signal. Shared between CAN task and main loop: hold display_data_mutex.
typedef struct {
  int32_t  raw;                 // Latest raw value
  int32_t  max;                 // Peak raw value (for peak recall), tracked whatever screen is shown
  bool     valid;               // Received within CAN_DATA_TIMEOUT_MS (false = show "--")
  bool     updated;             // New data or validity change since the display last consumed it
  unsigned long last_update;    // millis() of last CAN update (0 = never received)
  int32_t  lo, hi;              // Lowest and highest raw value since the graphs' last point (Graph.h)
  bool     fresh;               // There was one
} SignalState;

// The built-in signals, then one for each gauge of the layout that shows a CAN signal (Layout.h), then two for each
// warning (its value and its i line's)
#define LAYOUT_MAX_SCREENS 16
#define LAYOUT_MAX_WARN 8
#define SIG_TOTAL (SIG_COUNT + 2 * LAYOUT_MAX_SCREENS + 2 * LAYOUT_MAX_WARN)
SignalState signals[SIG_TOTAL] = {};
SemaphoreHandle_t display_data_mutex = NULL;

#define CAN_DATA_TIMEOUT_MS 500 // Show "--" after 500ms of no updates

// Barometric pressure for converting absolute MAP to boost, from M1 Ambient_Pressure (0x64A).
// Standard sea-level pressure is used until a plausible 0x64A value arrives.
#define AMBIENT_FALLBACK_KPA 101.3f
volatile float ambient_press_kpa = AMBIENT_FALLBACK_KPA;

// Engine_Speed (0x640 B0-1, rpm), for the low battery notice
volatile uint16_t engine_rpm = 0;
volatile unsigned long last_rpm_time = 0;   // 0 = never received

// Knock retard per cylinder (raw x0.1 °), from 0x64B.
// SIG_KNOCK_RETARD holds the worst of them. Hold display_data_mutex.
#define KNOCK_CYLINDERS 8
uint8_t knock_trim[KNOCK_CYLINDERS] = {};
uint8_t knock_peaks[KNOCK_CYLINDERS] = {};   // Each one's most since the peaks were cleared
uint8_t knock_worst_cyl = 0;  // Cylinder (1-based) with the most retard now; 0 = no retard
uint8_t knock_peak_cyl = 0;   // Cylinder that set the peak shown in peak recall; 0 = none

// ============================================================================
// SETTINGS (backlight and color thresholds)
// ============================================================================
// Changed with the console's "set" command, over USB or CAN (AstoCAN Config app), and kept in NVS
// namespace "gcfg". Written by whichever task runs the command, read by the main loop: single floats, so
// no lock is needed; cfg_changed tells the main loop to redraw colors and the backlight.
typedef struct {
  float bl_day, bl_night;                 // Backlight % (1-100)
  float ect_cold, ect_hot;                // Coolant °F: blue below cold, red at or above hot
  float oil_psi_low;                      // Oil pressure: red below (while above 0)
  float afr_low, afr_high;                // AFR: green inside, red outside
  float fuel_psi_low;                     // Low-side fuel pressure: red below (while above 0)
  float inj_duty_high;                    // Injector duty %: red at or above
  float oil_cold, oil_hot;                // Oil temp °F: blue below cold, red at or above hot
  float iat_hot;                          // Intake air °F: red at or above
  float trans_hot;                        // Gearbox °F: red at or above
  float fuel_temp_hot;                    // Fuel temp °F: red at or above
  float knock_red;                        // Knock retard °: red at or above
  float batt_low, batt_run_low;           // Battery V: notice below, engine off / running (0 = never)
} GaugeConfig;

GaugeConfig cfg;
volatile bool cfg_changed = false;

typedef struct {
  const char *key;      // NVS key and setting name (max 15 chars)
  float      *value;
  float       def, lo, hi;
  uint8_t     decimals;
  const char *unit;
  const char *what;
} CfgItem;

static const CfgItem CFG_ITEMS[] = {
  { "bl_day",        &cfg.bl_day,        30,  1,   100, 0, "%",   "Backlight by day" },
  { "bl_night",      &cfg.bl_night,      10,  1,   100, 0, "%",   "Backlight with the headlights on" },
  { "ect_cold",      &cfg.ect_cold,      100, 0,   300, 0, "°F",  "Coolant: blue below" },
  { "ect_hot",       &cfg.ect_hot,       210, 0,   300, 0, "°F",  "Coolant: red at or above" },
  { "oil_psi_low",   &cfg.oil_psi_low,   20,  0,   150, 0, "PSI", "Oil pressure: red below" },
  { "afr_low",       &cfg.afr_low,       12,  5,   25,  1, "",    "AFR: red below" },
  { "afr_high",      &cfg.afr_high,      16,  5,   25,  1, "",    "AFR: red above" },
  { "fuel_psi_low",  &cfg.fuel_psi_low,  40,  0,   150, 0, "PSI", "Fuel pressure: red below" },
  { "inj_duty_high", &cfg.inj_duty_high, 85,  0,   100, 0, "%",   "Injector duty: red at or above" },
  { "oil_cold",      &cfg.oil_cold,      150, 0,   350, 0, "°F",  "Oil temp: blue below" },
  { "oil_hot",       &cfg.oil_hot,       260, 0,   350, 0, "°F",  "Oil temp: red at or above" },
  { "iat_hot",       &cfg.iat_hot,       140, 0,   300, 0, "°F",  "Intake air: red at or above" },
  { "trans_hot",     &cfg.trans_hot,     250, 0,   350, 0, "°F",  "Gearbox temp: red at or above" },
  { "fuel_temp_hot", &cfg.fuel_temp_hot, 140, 0,   300, 0, "°F",  "Fuel temp: red at or above" },
  { "knock_red",     &cfg.knock_red,     1.0, 0.1, 20,  1, "°",   "Knock retard: red at or above" },
  { "batt_low",      &cfg.batt_low,      11.8, 0,  16,  1, "V",   "Battery: notice below, engine off (0 = never)" },
  { "batt_run_low",  &cfg.batt_run_low,  12.8, 0,  16,  1, "V",   "Battery: notice below, engine running (0 = never)" },
};
const uint8_t NUM_CFG_ITEMS = sizeof(CFG_ITEMS) / sizeof(CFG_ITEMS[0]);

// ============================================================================
// SCREEN DEFINITIONS
// ============================================================================

#define COLOR_WHITE lv_color_hex(0xFFFFFF)
#define COLOR_RED   lv_color_hex(0xFF0000)
#define COLOR_GREEN lv_color_hex(0x00FF00)
#define COLOR_BLUE  lv_color_hex(0x0000FF)
#define COLOR_BLACK lv_color_hex(0x000000)
#define COLOR_WARNING_BG lv_color_hex(0x500000) // Dark red background while an ECU warning is active

// One half of the display: what it shows and how
typedef struct {
  const char *title;
  SignalId    signal;
  float     (*scale)(float raw);      // Raw CAN value → display units
  uint8_t     decimals;               // 0 = integer, 1 = one decimal place
  lv_color_t (*color)(float value);   // Text color for a scaled value (NULL = always white)
  const char *(*text)(float value);   // Show this text instead of the number (NULL = numeric)
  // Title that changes with the data (NULL = fixed title). recall = peak recall is showing.
  // Called with display_data_mutex held.
  void (*dynamic_title)(char *buf, size_t len, bool recall);
} GaugeDef;

// A value the gauge knows (Layout.h: b=<key>), with how it shows by default
typedef struct {
  const char *key;
  GaugeDef    g;
  const char *unit;                   // What g.scale gives
  const char *what;
  const float *limit[2];              // The settings its colors change at (NULL: none), lines on its graph
  float       graph_lo, graph_hi;     // The scale of its graph or bar (Graph.h); both 0: none unless the layout asks
  bool        bar;                    // It's a bar
} BuiltinGauge;

// Cruise is enabled (Cruise_Enable = Cruise Control or Speed Limit) with live 0x661 data.
// Drives the cruise screen's availability and the cruise icon.
// Updated by update_cruise_screen(); main loop only.
bool cruise_available = false;

// Lambdas rather than functions: the Arduino IDE inserts auto-generated prototypes above
// the first function in the sketch, which must come after these type definitions.
static lv_color_t (*const afr_color)(float) = [](float v) {
  if (v <= 0) return COLOR_WHITE;
  return (v < cfg.afr_low || v > cfg.afr_high) ? COLOR_RED : COLOR_GREEN;
};

// What the screens can show. The screens themselves, and how each value shows, are the layout (Layout.h); without
// one saved, the gauge has its built-in screens (DEFAULT_LAYOUT), these values in pairs.
static const BuiltinGauge BUILTINS[] = {
  { "ect",        { "ECT °F",      SIG_COOLANT_TEMP, [](float r) { return (r - 40) * 9.0f / 5.0f + 32.0f; }, 0,
      [](float v) { return (v < cfg.ect_cold) ? COLOR_BLUE : (v >= cfg.ect_hot) ? COLOR_RED : COLOR_WHITE; } },
    "°F", "Coolant temperature", { &cfg.ect_cold, &cfg.ect_hot }, 60, 260, true },
  { "oil_psi",    { "Oil PSI",     SIG_OIL_PRESS,    [](float r) { return r * 0.1f / 6.895f; }, 0,
      [](float v) { return (v > 0 && v < cfg.oil_psi_low) ? COLOR_RED : COLOR_WHITE; } },
    "PSI", "Oil pressure", { &cfg.oil_psi_low }, 0, 100, true },
  // AFR (Lambda × 14.7), green 12-16, red otherwise
  { "afr1",       { "AFR B1",      SIG_LAMBDA_B1,    [](float r) { return r * 0.01f * 14.7f; }, 1, afr_color },
    "AFR", "Air/fuel ratio, bank 1", { &cfg.afr_low, &cfg.afr_high }, 10, 18 },
  { "afr2",       { "AFR B2",      SIG_LAMBDA_B2,    [](float r) { return r * 0.01f * 14.7f; }, 1, afr_color },
    "AFR", "Air/fuel ratio, bank 2", { &cfg.afr_low, &cfg.afr_high }, 10, 18 },
  { "map",        { "MAP PSI",     SIG_MAP,          [](float r) { return (r * 0.1f - ambient_press_kpa) / 6.895f; }, 1, NULL }, // Absolute → gauge PSI
    "PSI", "Boost (manifold pressure above the outside air)", {}, -15, 20, true },
  { "speed",      { "Speed MPH",   SIG_SPEED,        [](float r) { return r * 0.1f / 1.60934f; }, 0, NULL },
    "mph", "Vehicle speed" },
  { "fuel_psi",   { "LS Fuel PSI", SIG_FUEL_PRESS,   [](float r) { return r * 0.1f / 6.895f; }, 0,
      [](float v) { return (v > 0 && v < cfg.fuel_psi_low) ? COLOR_RED : COLOR_WHITE; } },  // Low while running
    "PSI", "Low-side fuel pressure", { &cfg.fuel_psi_low }, 0, 100, true },
  { "inj_duty",   { "Inj Duty %",  SIG_INJ_DUTY,     [](float r) { return r; }, 0,
      [](float v) { return (v >= cfg.inj_duty_high) ? COLOR_RED : COLOR_WHITE; } },
    "%", "Injector duty cycle", { &cfg.inj_duty_high }, 0, 100, true },
  { "ethanol",    { "Ethanol %",   SIG_ETHANOL,      [](float r) { return r; }, 0, NULL },
    "%", "Ethanol content" },
  { "battery",    { "Battery V",   SIG_BATTERY,      [](float r) { return r * 0.1f; }, 1, NULL },
    "V", "Battery voltage" },
  { "oil_temp",   { "Oil °F",      SIG_OIL_TEMP,     [](float r) { return (r - 40) * 9.0f / 5.0f + 32.0f; }, 0,
      [](float v) { return (v < cfg.oil_cold) ? COLOR_BLUE : (v >= cfg.oil_hot) ? COLOR_RED : COLOR_WHITE; } },
    "°F", "Oil temperature", { &cfg.oil_cold, &cfg.oil_hot }, 60, 320, true },
  { "iat",        { "IAT °F",      SIG_IAT,          [](float r) { return r * 0.1f * 9.0f / 5.0f + 32.0f; }, 0,
      [](float v) { return (v >= cfg.iat_hot) ? COLOR_RED : COLOR_WHITE; } },
    "°F", "Intake air temperature", { &cfg.iat_hot }, 30, 200, true },
  { "trans_temp", { "Trans °F",    SIG_GEARBOX_TEMP, [](float r) { return (r - 40) * 9.0f / 5.0f + 32.0f; }, 0,
      [](float v) { return (v >= cfg.trans_hot) ? COLOR_RED : COLOR_WHITE; } },
    "°F", "Gearbox temperature", { &cfg.trans_hot }, 60, 300, true },
  { "fuel_temp",  { "Fuel °F",     SIG_FUEL_TEMP,    [](float r) { return (r - 40) * 9.0f / 5.0f + 32.0f; }, 0,
      [](float v) { return (v >= cfg.fuel_temp_hot) ? COLOR_RED : COLOR_WHITE; } },
    "°F", "Fuel temperature", { &cfg.fuel_temp_hot }, 30, 200, true },
  { "timing",     { "Timing °",    SIG_IGN_TIMING,   [](float r) { return r * 0.1f; }, 1, NULL },
    "°", "Ignition timing" },
  // Knock retard: worst cylinder, named in the title
  { "knock",      { "Knock",       SIG_KNOCK_RETARD, [](float r) { return r * 0.1f; }, 1,
      [](float v) { return (v >= cfg.knock_red) ? COLOR_RED : COLOR_WHITE; }, NULL,
      [](char *buf, size_t len, bool recall) {
        uint8_t cyl = recall ? knock_peak_cyl : knock_worst_cyl;
        if (cyl) snprintf(buf, len, "Knock Cyl %u", (unsigned)cyl);
        else snprintf(buf, len, "Knock");
      } },
    "°", "Knock retard, worst cylinder", { &cfg.knock_red }, 0, 5, true },
  { "cruise",     { "Cruise",      SIG_CRUISE_ON,    [](float r) { return r; }, 0,
      [](float v) { return (v >= 1) ? COLOR_GREEN : COLOR_WHITE; },
      [](float v) { return (v >= 1) ? "On" : "Off"; } },
    "", "Cruise engaged (On / Off)" },
  { "cruise_set", { "Set MPH",     SIG_CRUISE_SET_SPEED, [](float r) { return r * 0.1f / 1.60934f; }, 0, NULL },
    "mph", "Cruise set speed" },
};
const uint8_t NUM_BUILTINS = sizeof(BUILTINS) / sizeof(BUILTINS[0]);

#include "Layout.h"   // The screens: what each shows, changed over USB or CAN

// Last value/color written to a gauge's label, so LVGL is only touched on change
typedef struct {
  float      value;
  lv_color_t color;
  bool       missing;   // Showing "--"
  bool       valid;     // Cache holds what's on screen (false forces a redraw)
} GaugeCache;

// Screen navigation pending flags (set from CAN task, consumed in main loop)
volatile bool screen_next_pending = false;
volatile bool screen_prev_pending = false;
volatile bool nav_next_down = false;        // The keypad's Next is held
volatile bool nav_prev_down = false;        // The keypad's Prev is held

// Max recall state
volatile bool max_recall_active = false;
volatile bool max_clear_active = false; // Track if we're clearing (vs recalling)
volatile unsigned long max_recall_start_time = 0;
volatile unsigned long max_recall_button_press_start = 0; // When button was first pressed
volatile bool max_recall_button_held = false; // Is the button currently held
volatile bool max_recall_cleared_this_press = false; // Already cleared during this hold
volatile unsigned long last_keypad_time = 0; // Last 0x17C message, to release a "held" button if the keypad goes quiet
#define KEYPAD_TIMEOUT_MS 500
#define MAX_RECALL_DISPLAY_MS 2000 // Show max values for 2 seconds after release
#define MAX_CLEAR_HOLD_MS 3000 // Hold 3 seconds to clear

// ============================================================================
// PERSISTENT STORAGE
// ============================================================================

// Persistent storage variables (hundredths of miles)
// Written by the odometer task (core 0) and the main loop (trip reset, core 1):
// any read-modify-write must hold odometer_mux.
volatile uint32_t odometer_miles = 0;
volatile uint32_t trip_miles = 0;
volatile uint32_t trip2_miles = 0;
portMUX_TYPE odometer_mux = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t save_task_handle = NULL; // Notify this task to request an immediate NVS save
uint8_t last_screen_mode = 0;
volatile uint8_t current_screen_mode = 0; // Index into the layout's screens currently shown (read by the CAN task)
uint8_t current_trip_display = 1; // 1 or 2, always starts at 1
// show_screen() put fresh titles and "0" values up: redraw both gauges on the next update, even for the screen
// that was already selected (after the boot screen, show_screen() restores the same mode), or a signal that has
// never arrived would keep showing "0" instead of "--". Main loop only.
bool screen_redraw_pending = false;

#include "CanConf.h"  // Configuration and firmware updates over CAN (needs FW_VERSION_STR above)
#include "GaugeWifi.h" // The Wi-Fi radio: the gauge's own network, or the home network
#include "Bridge.h"   // Wi-Fi to CAN bridge, for the AstoCAN Config app; the Wi-Fi's remembered on/off
#include "RestartLog.h"  // Why the gauge last started, and what was going on before
#include "Graph.h"    // A value's last seconds, or a bar, under its number

// New firmware starts unconfirmed: it confirms itself after 10 s of running, or, after an update over CAN,
// when the app confirms it (CanConf.h). A crash or a restart before that and the bootloader goes back to the
// previous firmware. (Needs a partition scheme with two app slots, e.g. "8M with spiffs (3MB APP/1.5MB SPIFFS)".)
// Defined here, after the types: the Arduino IDE puts its generated prototypes above the first function.
extern "C" bool verifyRollbackLater() { return true; }

// ms since a time another task writes. It's read before the clock: the other way round, a time written in between
// would be in the future, and count as 49 days old.
static inline uint32_t ms_since(const volatile unsigned long &t) {
  const uint32_t then = t;
  return (uint32_t)millis() - then;
}

// Settings from NVS (defaults for any not saved). Before the tasks start.
void load_config() {
  Preferences p;
  p.begin("gcfg", true);
  for (uint8_t i = 0; i < NUM_CFG_ITEMS; i++) {
    const CfgItem &c = CFG_ITEMS[i];
    float v = p.getFloat(c.key, c.def);
    *c.value = (v >= c.lo && v <= c.hi) ? v : c.def;
  }
  p.end();
}

// ============================================================================
// ODOMETER TRACKING
// ============================================================================

// Odometer tracking variables
volatile uint16_t current_speed_x10 = 0; // Current speed in tenths of MPH (keeps fraction for odometer accuracy)
portMUX_TYPE speed_mutex = portMUX_INITIALIZER_UNLOCKED;
volatile bool odometer_display_pending = false; // Flag to trigger odometer display update
volatile bool force_odometer_refresh = false;   // Force cache bypass on next odometer update

// Load values from NVS flash
void load_persistent_data() {
  preferences.begin("gauge", true); // Read-only
  
  // Load odometer/trip as hundredths of miles (default: 5862500 = 58,625.00 miles)
  odometer_miles = preferences.getUInt("odometer", 5862500);
  trip_miles = preferences.getUInt("trip", 51000); // Default: 510.00 miles
  trip2_miles = preferences.getUInt("trip2", 0); // Default: 0.00 miles
  last_screen_mode = preferences.getUChar("screen_mode", 0); // Default: mode 0
  
  preferences.end();
  
  Serial.printf("Loaded from NVS: Odometer=%lu, Trip1=%lu, Trip2=%lu, Mode=%d\n", 
                odometer_miles, trip_miles, trip2_miles, last_screen_mode);
}

// Save values to NVS flash. Only called from periodic_save_task (Preferences is not thread-safe);
// other code should call request_save() instead.
bool save_persistent_data(uint32_t odo, uint32_t trip1, uint32_t trip2, uint8_t mode) {
  if (!preferences.begin("gauge", false)) return false; // Open in read-write mode

  bool ok = preferences.putUInt("odometer", odo) != 0;
  ok = preferences.putUInt("trip", trip1) != 0 && ok;
  ok = preferences.putUInt("trip2", trip2) != 0 && ok;
  ok = preferences.putUChar("screen_mode", mode) != 0 && ok;

  preferences.end();
  return ok;
}

// Ask the save task to write to NVS now instead of waiting for the next 10s check
void request_save() {
  if (save_task_handle != NULL) {
    xTaskNotifyGive(save_task_handle);
  }
}

// Periodic save task - saves every 10 seconds (or immediately on request) if values changed
void periodic_save_task(void *arg) {
  uint32_t last_odometer = odometer_miles;
  uint32_t last_trip = trip_miles;
  uint32_t last_trip2 = trip2_miles;
  uint8_t last_mode = last_screen_mode;

  while (1) {
    // Wake every 10 seconds, or early when request_save() notifies us
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10000));

    restart_log_save();

    // Take a consistent snapshot of the counters
    portENTER_CRITICAL(&odometer_mux);
    uint32_t odo = odometer_miles;
    uint32_t trip1 = trip_miles;
    uint32_t trip2 = trip2_miles;
    portEXIT_CRITICAL(&odometer_mux);
    uint8_t mode = last_screen_mode;

    // Only save if values have changed. If it fails, the next pass tries again
    if ((odo != last_odometer || trip1 != last_trip ||
         trip2 != last_trip2 || mode != last_mode) && save_persistent_data(odo, trip1, trip2, mode)) {
      last_odometer = odo;
      last_trip = trip1;
      last_trip2 = trip2;
      last_mode = mode;
    }
  }
}

// Format hundredths of a mile as miles with one decimal, truncated like a real odometer
void format_miles(char *buf, size_t len, uint32_t hundredths) {
  snprintf(buf, len, "%lu.%lu", (unsigned long)(hundredths / 100), (unsigned long)((hundredths / 10) % 10));
}

// Update odometer/trip display labels
void update_odometer_display() {
  static uint32_t last_displayed_odometer = 0;
  static uint32_t last_displayed_trip = 0;
  static uint8_t last_displayed_trip_num = 0;

  // Snapshot so the compare and the displayed text use the same value
  portENTER_CRITICAL(&odometer_mux);
  uint32_t odo = odometer_miles;
  uint32_t trip = (current_trip_display == 1) ? trip_miles : trip2_miles;
  portEXIT_CRITICAL(&odometer_mux);

  char text[16];
  if (odo != last_displayed_odometer || force_odometer_refresh) {
    format_miles(text, sizeof(text), odo);
    lv_label_set_text(odometer_value, text);
    last_displayed_odometer = odo;
  }

  bool trip_changed = (current_trip_display != last_displayed_trip_num);
  if (trip_changed) {
    lv_label_set_text_static(trip_label, (current_trip_display == 1) ? "Trip 1" : "Trip 2");
    last_displayed_trip_num = current_trip_display;
  }

  if (trip_changed || trip != last_displayed_trip || force_odometer_refresh) {
    format_miles(text, sizeof(text), trip);
    lv_label_set_text(trip_value, text);
    last_displayed_trip = trip;
  }

  force_odometer_refresh = false;
}

// Reset the currently displayed trip meter (main loop only: updates LVGL)
void reset_current_trip() {
  portENTER_CRITICAL(&odometer_mux);
  if (current_trip_display == 1) {
    trip_miles = 0;
  } else {
    trip2_miles = 0;
  }
  portEXIT_CRITICAL(&odometer_mux);
  Serial.printf("Trip %d meter reset\n", current_trip_display);

  update_odometer_display();
  request_save(); // Save immediately
}

// Toggle the display between trip 1 and trip 2 (main loop only: updates LVGL)
void switch_trip_display() {
  current_trip_display = (current_trip_display == 1) ? 2 : 1;
  Serial.printf("Switched to Trip %d\n", current_trip_display);

  update_odometer_display();
}

// Called from Screens.cpp when the main screen finishes loading after the boot screen
// (LV_EVENT_SCREEN_LOADED, so this runs in the LVGL/main loop context)
void on_main_screen_loaded() {
  Serial.printf("Boot complete, restoring mode %d\n", last_screen_mode);
  show_screen(last_screen_mode);
  update_display_from_can_data();  // LVGL draws the screen right after this
  update_graphs(ecu_warning_shown);

  force_odometer_refresh = true;  // Bypass cache — screen just loaded fresh
  update_odometer_display();

  main_screen_loaded_time = millis();  // Starts the startup icon display
}

// Adds the distance driven to the odometer and trips: the speed ten times a second, times the time that really passed
// (a pass takes a little over 100 ms when the core is busy).
void odometer_update_task(void *arg) {
  const uint32_t HUNDREDTH = 360000;     // 0.01 mile, in 0.1 mph x ms
  uint32_t driven = 0;                   // Not added yet
  uint32_t last = millis();

  while (1) {
    vTaskDelay(pdMS_TO_TICKS(100));
    const uint32_t now = millis();
    portENTER_CRITICAL(&speed_mutex);
    const uint32_t speed = current_speed_x10;
    portEXIT_CRITICAL(&speed_mutex);
    driven += speed * (now - last);
    last = now;
    if (driven < HUNDREDTH) continue;

    const uint32_t add = driven / HUNDREDTH;
    driven -= add * HUNDREDTH;
    portENTER_CRITICAL(&odometer_mux);
    odometer_miles = odometer_miles + add;
    trip_miles = trip_miles + add;
    trip2_miles = trip2_miles + add;
    portEXIT_CRITICAL(&odometer_mux);
    odometer_display_pending = true;     // Shown by the main loop (LVGL)
  }
}

void drivers_init(void) {
  board_init();
  lcd_init();
  lvgl_init();
}

#if BOARD_HAS_CAN2
// CAN2 listens and counts. Nothing uses its data yet: the bus it will be on may use the M1's IDs for something else,
// so its frames must not go through receive_can_task()'s decoder. Decode what's wanted from it here.
volatile bool can2_started = false;
volatile uint32_t can2_rx_total = 0;

void can2_task(void *arg) {
  vTaskDelay(pdMS_TO_TICKS(5000));
  while (!can2_init()) {
    Serial.println("CAN2 init failed, retrying");
    vTaskDelay(pdMS_TO_TICKS(CAN_INIT_RETRY_MS));
  }
  can2_started = true;
  Serial.println("CAN2 started (listening only)");
  for (;;) {
    twai_message_t message;
    if (can2_receive(&message, portMAX_DELAY) == ESP_OK) can2_rx_total++;
  }
}
#endif

void delayed_can_init_task(void *arg)
{
  Serial.println("Delayed CAN init task started, waiting 5 seconds...");
  vTaskDelay(pdMS_TO_TICKS(5000));
  while (!canbus_init()) {
    Serial.printf("CAN init failed, retrying in %d ms\n", CAN_INIT_RETRY_MS);
    vTaskDelay(pdMS_TO_TICKS(CAN_INIT_RETRY_MS));
  }
  can_initiated = true;
  Serial.println("CANbus initialized, flag set");
  vTaskDelete(NULL);
}

// Big-endian 16-bit value from two CAN bytes (M1 signals are Motorola byte order)
static inline uint16_t be16(const uint8_t *bytes) {
  return ((uint16_t)bytes[0] << 8) | bytes[1];
}

// Store a new raw reading and track its peak. Caller must hold display_data_mutex.
void update_signal(int id, int32_t raw, unsigned long now) {
  SignalState &sig = signals[id];
  if (sig.last_update == 0 || raw > sig.max) sig.max = raw;  // First reading seeds the peak (may be negative)
  if (!sig.fresh || raw < sig.lo) sig.lo = raw;
  if (!sig.fresh || raw > sig.hi) sig.hi = raw;
  sig.fresh = true;
  sig.raw = raw;
  sig.valid = true;
  sig.updated = true;
  sig.last_update = now;
}

// Worst cylinder's knock retard into SIG_KNOCK_RETARD, and which cylinder it is.
// Caller must hold display_data_mutex.
void update_knock(unsigned long now) {
  uint8_t worst = 0, cyl = 0;
  for (int i = 0; i < KNOCK_CYLINDERS; i++) {
    if (knock_trim[i] > knock_peaks[i]) knock_peaks[i] = knock_trim[i];
    if (knock_trim[i] > worst) {
      worst = knock_trim[i];
      cyl = i + 1;
    }
  }
  knock_worst_cyl = cyl;

  SignalState &sig = signals[SIG_KNOCK_RETARD];
  bool new_peak = (sig.last_update == 0 || worst > sig.max);
  update_signal(SIG_KNOCK_RETARD, worst, now);
  if (new_peak) knock_peak_cyl = cyl;
}

void receive_can_task(void *arg) {
  while (!can_initiated) {
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  
  Serial.println("CAN receive task starting...");
  
  uint32_t alerts;
  uint32_t stats_rx = 0;
  uint32_t last_stats_time = millis();
  bool bus_recovering = false;

  // Previous state of the 0x17C screen nav bits, for rising-edge detection
  bool nav_next_last = false;
  bool nav_prev_last = false;

  while (1) {
    can_read_alerts(&alerts);

    // Bus-off: controller stops participating until recovery completes (128 x 11 recessive bits)
    if (alerts & TWAI_ALERT_BUS_OFF) {
      Serial.println("CAN bus-off, initiating recovery...");
      can_initiate_recovery();
      bus_recovering = true;
    }
    if (alerts & TWAI_ALERT_BUS_RECOVERED) {
      Serial.println("CAN bus recovered, restarting driver");
      can_restart();
      bus_recovering = false;
    }
    if (bus_recovering) {
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }

    if (alerts & TWAI_ALERT_BUS_ERROR) {
      // Individual bus errors are handled by the controller; just count them
      can_bus_errors = can_bus_errors + 1;
    }

    // Blocks up to 10ms when the queue is empty, which also yields to other core 0 tasks
    twai_message_t message = {};
    esp_err_t err = can_receive(&message, pdMS_TO_TICKS(10));
    
    if (err == ESP_OK) {
      can_rx_total = can_rx_total + 1;
      bridge_frame(message);
      if (cc_from_rx(message)) continue;  // AstoCAN configuration frame (29-bit, prefix 0x1FFA): CanConf task
      unsigned long now_msg = millis(); // Capture time once, outside any critical section

      // The values below are in 11-bit data frames, and whole: the M1 always sends 8 bytes
      const uint32_t id = message.identifier;
      const uint8_t need = id == 0x6F1 || id == 0x178 ? 1 : id == 0x17C ? 2 : id == 0x6A8 ? 6 : 8;
      const bool ours = !message.extd && !message.rtr && message.data_length_code >= need;

      xSemaphoreTake(display_data_mutex, portMAX_DELAY);
      if (ours) switch (id) {
        // ---- M1 ECU native messages ----

        case 0x640:
          // Inlet_Manifold_Pressure: bit 23|16@0+ = B2-B3, x0.1 kPa
          update_signal(SIG_MAP, be16(&message.data[2]), now_msg);
          // Inlet_Air_Temperature: bit 39|16@0- = B4-B5, signed, x0.1 °C
          update_signal(SIG_IAT, (int16_t)be16(&message.data[4]), now_msg);
          // Engine_Speed: bit 7|16@0+ = B0-B1, x1 rpm
          engine_rpm = be16(&message.data[0]);
          last_rpm_time = now_msg;
          break;

        case 0x642:
          // Ignition_Timing: bit 39|16@0- = B4-B5, signed, x0.1 °
          update_signal(SIG_IGN_TIMING, (int16_t)be16(&message.data[4]), now_msg);
          break;

        case 0x64B:
          // Ignition_Cyl_1..8_Trim_Knock: B0-B7, x0.1 °
          for (int i = 0; i < 8; i++) knock_trim[i] = message.data[i];
          update_knock(now_msg);
          break;

        case 0x64F:
          // Gearbox_Temperature: bit 39|8@0+ = B4, x1 -40 °C
          update_signal(SIG_GEARBOX_TEMP, message.data[4], now_msg);
          break;

        case 0x641:
          // Fuel_Pressure_Sensor: bit 39|16@0+ = B4-B5, x0.1 kPa
          update_signal(SIG_FUEL_PRESS, be16(&message.data[4]), now_msg);
          // Fuel_Injector_Primary_Duty_Cycle: bit 55|8@0+ = B6, x1 %
          update_signal(SIG_INJ_DUTY, message.data[6], now_msg);
          break;

        case 0x644:
          // Engine_Oil_Pressure: bit 55|16@0+ = B6-B7, x0.1 kPa
          update_signal(SIG_OIL_PRESS, be16(&message.data[6]), now_msg);
          break;

        case 0x649:
          // Coolant_Temperature: B0, Engine_Oil_Temperature: B1, Fuel_Temperature: B2 (all x1 -40 °C);
          // ECU_Battery_Voltage: B5, x0.1 V
          update_signal(SIG_COOLANT_TEMP, message.data[0], now_msg);
          update_signal(SIG_OIL_TEMP, message.data[1], now_msg);
          update_signal(SIG_FUEL_TEMP, message.data[2], now_msg);
          update_signal(SIG_BATTERY, message.data[5], now_msg);
          break;

        case 0x64A: {
          // Ambient_Pressure: bit 55|16@0- = B6-B7, signed, x0.1 kPa
          float kpa = (int16_t)be16(&message.data[6]) * 0.1f;
          if (kpa >= 60.0f && kpa <= 110.0f) ambient_press_kpa = kpa; // Ignore implausible/unset values
          break;
        }

        case 0x651:
          // Exhaust_Lambda_Bank_1: B2, Exhaust_Lambda_Bank_2: B3, x0.01 LA
          update_signal(SIG_LAMBDA_B1, message.data[2], now_msg);
          update_signal(SIG_LAMBDA_B2, message.data[3], now_msg);
          break;

        case 0x659:
          // Vehicle_Speed: bit 39|16@0+ = B4-B5, x0.1 km/h
          update_signal(SIG_SPEED, be16(&message.data[4]), now_msg);
          break;

        case 0x661:
          // M1_Cruise_0x661: Cruise_Enable 7|2, Cruise_State_On 5|1, Cruise_Speed_Display 11|12 (x0.1 km/h)
          update_signal(SIG_CRUISE_ENABLE, (message.data[0] >> 6) & 0x03, now_msg);
          update_signal(SIG_CRUISE_ON, (message.data[0] >> 5) & 0x01, now_msg);
          update_signal(SIG_CRUISE_SET_SPEED, ((uint16_t)(message.data[1] & 0x0F) << 8) | message.data[2], now_msg);
          break;

        case 0x670:
          // Fuel_Composition: B5, x1 %
          update_signal(SIG_ETHANOL, message.data[5], now_msg);
          break;

        case 0x178:
          // Light on the steering wheel's button: byte 0, bit 6 = the ECU is recording a log
          if ((message.data[0] >> 6) & 0x01) last_logging_time = now_msg;
          break;

        case 0x17C: {
          // Screen navigation: byte 1, bit 4 = next screen, bit 5 = prev screen.
          // Bits stay set while the button is held, so only act on the 0 -> 1 transition.
          bool nav_next = (message.data[1] >> 4) & 0x01;
          bool nav_prev = (message.data[1] >> 5) & 0x01;
          if (nav_next && !nav_next_last) {
            screen_next_pending = true;
          }
          if (nav_prev && !nav_prev_last) {
            screen_prev_pending = true;
          }
          nav_next_last = nav_next;
          nav_prev_last = nav_prev;
          nav_next_down = nav_next;
          nav_prev_down = nav_prev;

          // Peak recall button: byte 1, bit 6 (1 = pressed, 0 = released)
          last_keypad_time = now_msg;
          bool button_now = (message.data[1] >> 6) & 0x01;
          
          if (button_now && !max_recall_button_held) {
            // Button just pressed - start tracking
            max_recall_button_held = true;
            max_recall_button_press_start = now_msg;
            max_recall_cleared_this_press = false;
            // Immediately show max recall
            max_recall_active = true;
            max_clear_active = false;
            max_recall_start_time = now_msg;
          } else if (button_now && max_recall_button_held) {
            // Button still held - check for 3-second clear threshold
            if (!max_recall_cleared_this_press && 
                (now_msg - max_recall_button_press_start >= MAX_CLEAR_HOLD_MS)) {
              // 3 seconds held - clear peaks for the current screen (restart them from the current value)
              uint8_t mode = current_screen_mode;
              if (mode < lay.n) {
                const Screen &screen = lay.s[mode];
                signals[screen.left.signal].max = signals[screen.left.signal].raw;
                signals[screen.right.signal].max = signals[screen.right.signal].raw;
                if (screen.left.signal == SIG_KNOCK_RETARD || screen.right.signal == SIG_KNOCK_RETARD) {
                  knock_peak_cyl = knock_worst_cyl;
                  memcpy(knock_peaks, knock_trim, sizeof(knock_peaks));
                }
                bar_low_forget = mode;
              }
              max_clear_active = true;
              max_recall_start_time = now_msg;
              max_recall_cleared_this_press = true;
            }
            // Keep max_recall_active while held
            max_recall_active = true;
            max_recall_start_time = now_msg;
          } else if (!button_now && max_recall_button_held) {
            // Button released - show max recall for 2 more seconds then fade
            max_recall_button_held = false;
            max_recall_start_time = now_msg;
            // max_recall_active stays true, will expire via MAX_RECALL_DISPLAY_MS
          }
          break;
        }

        case 0x64E: {
          if ((message.data[3] >> 5) & 0x01) {
            last_launch_time = now_msg;
          }
          if ((message.data[3] >> 4) & 0x01) {
            last_tcs_time = now_msg;
          }
          break;
        }

        case 0x650: {
          if ((message.data[7] >> 6) & 0x01) {
            last_two_step_time = now_msg;
          }
          break;
        }

        case 0x64C: {
          // ECU Warning flags from M1
          // Byte 5 (data[5]): bit0=Fuel_Pressure, bit1=Crankcase_Pressure,
          //   bit3=Oil_Pressure, bit4=Oil_Temp, bit5=Engine_Speed,
          //   bit6=Coolant_Pressure, bit7=Coolant_Temp
          // Byte 6 (data[6]): bit7=Knock
          uint8_t flags = 0;
          uint8_t b5 = message.data[5];
          if (b5 & (1 << 0)) flags |= WARN_FUEL_PRESSURE;
          if (b5 & (1 << 1)) flags |= WARN_CRANKCASE_PRESS;
          if (b5 & (1 << 3)) flags |= WARN_OIL_PRESSURE;
          if (b5 & (1 << 4)) flags |= WARN_OIL_TEMP;
          if (b5 & (1 << 5)) flags |= WARN_ENGINE_SPEED;
          if (b5 & (1 << 6)) flags |= WARN_COOLANT_PRESSURE;
          if (b5 & (1 << 7)) flags |= WARN_COOLANT_TEMP;
          if (message.data[6] & (1 << 7)) flags |= WARN_KNOCK;
          ecu_warning_flags = flags;
          last_warning_time = now_msg;
          break;
        }

        case 0x6F1:
          // Aston CAN BCM BodyLightingStatus: Headlamp_Dip_On = B0 bit 1
          headlights_on = (message.data[0] >> 1) & 0x01;
          last_lighting_time = now_msg;
          break;

        case 0x6A8: {
          if (message.data[5]) {
            last_exhaust_bypass_time = now_msg;
          }
          break;
        }
      }
      if (!message.rtr) layout_decode(message, now_msg);  // The layout's own CAN signals (any id, also those above)
      xSemaphoreGive(display_data_mutex);

      // Update current_speed_x10 outside the critical section (avoids nested lock with speed_mutex)
      if (ours && id == 0x659) {
        uint16_t spd_raw = be16(&message.data[4]);
        portENTER_CRITICAL(&speed_mutex);
        // raw is 0.1 km/h, so raw / 1.60934 = tenths of MPH
        current_speed_x10 = (uint16_t)(spd_raw / 1.60934f + 0.5f);
        portEXIT_CRITICAL(&speed_mutex);
      }

      if (millis() - last_stats_time > 10000) {
        Serial.printf("CAN: %lu msgs, %lu missed, %lu bus errors\n", (unsigned long)(can_rx_total - stats_rx),
                      (unsigned long)can_missed_count(), (unsigned long)can_bus_errors);
        last_stats_time = millis();
        stats_rx = can_rx_total;
      }

    } else if (err != ESP_ERR_TIMEOUT) {
      Serial.printf("CAN RX error: %s\n", esp_err_to_name(err));
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
}

// Format, color, and write one gauge value to its label (skips unchanged text/color)
// missing = no current data: shows "--" in white
void update_gauge_label(lv_obj_t *label, GaugeCache &cache, const Gauge &gauge, int32_t raw, bool missing) {
  float value = missing ? 0 : gauge_value(gauge, raw);
  lv_color_t color = missing ? COLOR_WHITE : gauge_color(gauge, raw);

  if (!cache.valid || missing != cache.missing || (!missing && value != cache.value)) {
    // Right-aligned so digits don't shift: 4 chars for integers ("   0"), 5 with decimals (" 14.7")
    char text[16];
    int width = (gauge.decimals == 0) ? 4 : 5;
    const char *word = missing ? "--" : gauge_text(gauge, raw);
    if (word) {
      snprintf(text, sizeof(text), "%*s", width, word);
    } else if (gauge.decimals == 0) {
      snprintf(text, sizeof(text), "%4d", (int)lroundf(value));  // rounded, as "status" reports it (34.99 PSI is 35)
    } else {
      snprintf(text, sizeof(text), "%5.*f", gauge.decimals, value);
    }
    lv_label_set_text(label, text);
    cache.value = value;
    cache.missing = missing;
  }
  if (!cache.valid || !lv_color_eq(color, cache.color)) {
    lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
    cache.color = color;
  }
  cache.valid = true;
}

// Track cruise state: switch to the cruise screen when a set speed first appears, and
// leave it (back to the last regular screen) when cruise is disabled or 0x661 goes quiet
void update_cruise_screen() {
  static bool speed_was_set = false;

  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  const SignalState &enable = signals[SIG_CRUISE_ENABLE];
  const SignalState &set_speed = signals[SIG_CRUISE_SET_SPEED];
  cruise_available = enable.valid && (enable.raw == 1 || enable.raw == 2); // Cruise Control or Speed Limit
  bool speed_set = cruise_available && set_speed.valid && set_speed.raw != 0;
  xSemaphoreGive(display_data_mutex);

  // Don't switch screens during the boot screen: on_main_screen_loaded() would override it.
  // speed_was_set stays unchanged, so a set speed still switches once the main screen is up.
  if (main_screen_loaded_time == 0) return;

  uint8_t mode = current_screen_mode, cruise_screen = lay.cruise;   // NO_SCREEN if the layout has none
  if (cruise_screen != NO_SCREEN && speed_set && !speed_was_set && mode != cruise_screen) {
    Serial.println("Cruise speed set, switching to cruise screen");
    show_screen(cruise_screen);
  } else if (!cruise_available && mode == cruise_screen) {
    Serial.println("Cruise disabled, leaving cruise screen");
    show_screen(last_screen_mode);
  }
  speed_was_set = speed_set;
}

void update_display_from_can_data(void) {
  static unsigned long last_update_time = 0;
  static GaugeCache left_cache = {}, right_cache = {};
  static uint8_t last_mode = 255;
  const unsigned long UPDATE_INTERVAL_MS = 100;
  
  // A new screen is filled in at once: the loop runs this before LVGL draws
  if (millis() - last_update_time < UPDATE_INTERVAL_MS && !screen_redraw_pending) return;
  last_update_time = millis();

  // A new layout (the "layout" command), or "screen <n>": before reading the mode
  if (layout_take()) {
    Serial.printf("New layout: %u screens\n", (unsigned)lay.n);
    if (main_screen_loaded_time) show_screen(screen_available(current_screen_mode) ? current_screen_mode : last_screen_mode);
    screen_redraw_pending = true;
  }
  int16_t go = screen_goto;
  if (go >= 0) {
    screen_goto = -1;
    if (main_screen_loaded_time && screen_available(go)) show_screen(go);
  }

  update_cruise_screen(); // May change screen, so run before reading the mode

  uint8_t mode = current_screen_mode;
  if (mode >= lay.n) mode = 0;   // Only until a new layout's screen is shown
  const Screen &screen = lay.s[mode];

  // update_screen_labels() resets the labels on a mode change, so the cache is stale
  // and both gauges must be redrawn even if no new data has arrived
  bool mode_changed = (mode != last_mode) || cfg_changed || screen_redraw_pending;  // A threshold change recolors like a new screen
  cfg_changed = false;
  screen_redraw_pending = false;
  if (mode_changed) {
    left_cache.valid = false;
    right_cache.valid = false;
    last_mode = mode;
  }

  int32_t left_raw = 0, right_raw = 0;
  bool left_missing = false, right_missing = false;
  bool has_update = false;
  char left_title[24] = "", right_title[24] = "";  // Filled only for gauges with a dynamic title

  // --- Snapshot signals under mutex, no nested locks ---
  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  const unsigned long now = millis();   // Holding the mutex: read earlier, a frame since then would count as very old

  // Peak recall state is shared with the CAN task's 0x17C handler, so it's only changed under the mutex.
  // Treat the peak recall button as released if the keypad stops sending while it was held
  if (max_recall_button_held && now - last_keypad_time > KEYPAD_TIMEOUT_MS) {
    max_recall_button_held = false;
    max_recall_start_time = now;
  }

  // Expire max recall (only when button is not held)
  bool recall_ended = false;
  if (max_recall_active && !max_recall_button_held &&
      (now - max_recall_start_time >= MAX_RECALL_DISPLAY_MS)) {
    max_recall_active = false;
    max_clear_active = false;
    recall_ended = true; // Redraw live values even if a signal has no new data
  }

  // Mark any signal that has gone quiet as missing
  for (int i = 0; i < SIG_TOTAL; i++) {
    SignalState &sig = signals[i];
    if (sig.valid && now - sig.last_update > CAN_DATA_TIMEOUT_MS) {
      sig.valid = false;
      sig.updated = true;
      if (i == SIG_SPEED) {
        // Stop the odometer accumulating at the last known speed
        portENTER_CRITICAL(&speed_mutex);
        current_speed_x10 = 0;
        portEXIT_CRITICAL(&speed_mutex);
      }
    }
  }

  SignalState &left_sig = signals[screen.left.signal];
  SignalState &right_sig = signals[screen.right.signal];
  if (left_sig.updated || right_sig.updated || max_recall_active || recall_ended || mode_changed) {
    left_raw  = max_recall_active ? left_sig.max  : left_sig.raw;
    right_raw = max_recall_active ? right_sig.max : right_sig.raw;
    // Peak recall shows "--" only for a signal never received; live view for any stale signal
    left_missing  = max_recall_active ? (left_sig.last_update == 0)  : !left_sig.valid;
    right_missing = max_recall_active ? (right_sig.last_update == 0) : !right_sig.valid;
    left_sig.updated = false;
    right_sig.updated = false;
    has_update = true;
    if (gauge_dynamic_title(screen.left))  screen.left.b->g.dynamic_title(left_title, sizeof(left_title), max_recall_active);
    if (gauge_dynamic_title(screen.right)) screen.right.b->g.dynamic_title(right_title, sizeof(right_title), max_recall_active);
  }

  xSemaphoreGive(display_data_mutex);
  // --- End of critical section ---

  if (!has_update) return;

  // update_screen_labels() put the fixed title back on a mode change, so forget what was shown
  static char shown_left_title[24] = "", shown_right_title[24] = "";
  if (mode_changed) {
    shown_left_title[0] = '\0';
    shown_right_title[0] = '\0';
  }
  if (left_title[0] && strcmp(left_title, shown_left_title) != 0) {
    set_gauge_title(false, left_title);
    strlcpy(shown_left_title, left_title, sizeof(shown_left_title));
  }
  if (right_title[0] && strcmp(right_title, shown_right_title) != 0) {
    set_gauge_title(true, right_title);
    strlcpy(shown_right_title, right_title, sizeof(shown_right_title));
  }

  update_gauge_label(left_label_value, left_cache, screen.left, left_raw, left_missing);
  update_gauge_label(right_label_value, right_cache, screen.right, right_raw, right_missing);
}

bool screen_available(uint8_t mode) {
  return mode < lay.n && (!lay.s[mode].cruise || cruise_available);
}

// Switch to a screen by index: sets titles and resets values. Only always-available screens
// are remembered in last_screen_mode (saved to NVS), so it is also the screen to return to.
void show_screen(uint8_t mode) {
  if (!screen_available(mode)) mode = lay.cruise == 0 ? 1 : 0; // Guard against a bad or unavailable saved value
  current_screen_mode = mode;
  screen_redraw_pending = true;
  gr_redraw = true;
  update_screen_labels(lay.s[mode].left.title, lay.s[mode].right.title);
  if (!lay.s[mode].cruise) {
    last_screen_mode = mode;
  }
}

// Step forward (+1) or back (-1) through the screens, wrapping around and
// skipping screens that aren't currently available
void change_screen(int delta) {
  uint8_t new_mode = current_screen_mode;
  for (uint8_t i = 0; i < lay.n; i++) {
    new_mode = (new_mode + lay.n + delta) % lay.n;
    if (screen_available(new_mode)) break;
  }
  show_screen(new_mode);
  Serial.printf("Screen changed to mode %d\n", new_mode);
}

// A press of Next or Prev puts a box or an alert away, or else changes the screen
void screen_key_press(ScreenKey &k, int delta, unsigned long now) {
  k.from = current_screen_mode;
  k.hold.press(now);
  if (!box_dismiss() && !warn_dismiss()) change_screen(delta);
}

// True once when it has been held long enough, back on the screen the press left
bool screen_key_held(ScreenKey &k, bool down, unsigned long now) {
  if (!k.hold.held(down, now)) return false;
  if (current_screen_mode != k.from && screen_available(k.from)) show_screen(k.from);
  return true;
}

void setup(void) {
  Serial.begin(115200);
  delay(100);
  Serial.println("1: Serial init");

  // Create mutexes before starting any tasks
  display_data_mutex = xSemaphoreCreateMutex();
  if (display_data_mutex == NULL) {
    // Only fails if the heap is exhausted at boot; nothing can run safely without it
    Serial.println("FATAL: display_data_mutex allocation failed, restarting");
    delay(1000);
    ESP.restart();
  }

  // Load persistent data from NVS
  load_persistent_data();
  load_config();
  load_layout();
  restart_log_begin();
  cc_load();  // Before the CAN tasks: the receive task hands it frames
  Serial.println("2: NVS loaded");
  
  drivers_init();
  Serial.println("3: Drivers init");
  
  set_backlight((uint8_t)cfg.bl_day);  // Dimmed later by update_backlight() if the headlights are on
  backlight_pct = (uint8_t)cfg.bl_day;
  Serial.println("4: Backlight set");
  
  screens_init();
  Serial.println("5: Screens init");
  
  board_ready();

  esp_reset_reason_t reason = esp_reset_reason();
  Serial.printf("Reset reason: %d\n", reason);

  // Core 0, above our other tasks there (updates, saving, Wi-Fi requests), so they can't make it miss frames
  xTaskCreatePinnedToCore(receive_can_task, "RX_CAN", 4096, NULL, 5, NULL, 0);
  xTaskCreatePinnedToCore(delayed_can_init_task, "Init_CAN", 4096, NULL, 1, NULL, 1);  
#if BOARD_HAS_CAN2
  xTaskCreatePinnedToCore(can2_task, "RX_CAN2", 4096, NULL, 1, NULL, 0);
#endif
  xTaskCreatePinnedToCore(periodic_save_task, "Save_NVS", 4096, NULL, 1, &save_task_handle, 0);
  xTaskCreatePinnedToCore(odometer_update_task, "Odometer", 4096, NULL, 1, NULL, 0);
  xTaskCreatePinnedToCore(cc_task, "CanConf", 8192, NULL, 1, NULL, 0);  // Configuration and updates over CAN
  
  // Screen mode and odometer are refreshed again in on_main_screen_loaded() after the boot screen

  // Reset the board if loop() stops running for 5s (core's task watchdog timeout, panic enabled).
  // The Arduino core feeds it before every loop() call.
  enableLoopWDT();

  Serial.println("Setup complete");
}

// Update ECU warning display (background color + warning text)
void update_ecu_warnings() {
  static uint8_t last_flags = 0;
  static bool last_warning_active = false;
  
  // Timeout: clear warnings if no 0x64C message received recently
  uint8_t flags = ecu_warning_flags;
  if (last_warning_time > 0 && ms_since(last_warning_time) > WARNING_TIMEOUT_MS) {
    flags = 0;
  }
  
  bool warning_active = (flags != 0);
  
  // Only update if state changed
  if (flags == last_flags && warning_active == last_warning_active) return;
  
  if (warning_active) {
    // Set background red on screen and both gauge containers
    lv_obj_set_style_bg_color(main_scr, COLOR_WARNING_BG, 0);
    lv_obj_set_style_bg_color(left_gauge_container, COLOR_WARNING_BG, LV_PART_MAIN);
    lv_obj_set_style_bg_color(right_gauge_container, COLOR_WARNING_BG, LV_PART_MAIN);
    
    // Build warning message — show highest priority warning
    const char* warn_text = "";
    if (flags & WARN_KNOCK)            warn_text = "Knock Retard Active";
    else if (flags & WARN_OIL_PRESSURE)     warn_text = "Oil PSI Low";
    else if (flags & WARN_FUEL_PRESSURE)    warn_text = "Fuel PSI Low";
    else if (flags & WARN_COOLANT_TEMP)     warn_text = "Coolant Temp High";
    else if (flags & WARN_OIL_TEMP)         warn_text = "Oil Temp High";
    else if (flags & WARN_COOLANT_PRESSURE) warn_text = "Coolant PSI High";
    else if (flags & WARN_CRANKCASE_PRESS)  warn_text = "Crankcase PSI High";
    else if (flags & WARN_ENGINE_SPEED)     warn_text = "Engine RPM High";
    
    // Show same message on both gauges
    lv_label_set_text_static(warning_label_left, warn_text);
    lv_label_set_text_static(warning_label_right, warn_text);
    lv_obj_clear_flag(warning_label_left, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(warning_label_right, LV_OBJ_FLAG_HIDDEN);
  } else {
    // Clear: restore black background and hide labels
    lv_obj_set_style_bg_color(main_scr, COLOR_BLACK, 0);
    lv_obj_set_style_bg_color(left_gauge_container, COLOR_BLACK, LV_PART_MAIN);
    lv_obj_set_style_bg_color(right_gauge_container, COLOR_BLACK, LV_PART_MAIN);
    lv_obj_add_flag(warning_label_left, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(warning_label_right, LV_OBJ_FLAG_HIDDEN);
  }
  
  last_flags = flags;
  last_warning_active = warning_active;
  ecu_warning_shown = warning_active;
}

// Dim the backlight while the headlights are on (0x6F1 Headlamp_Dip_On).
// Falls back to day brightness if the BCM goes quiet, so a lost message can't leave the gauge dim.
// Off while an update is written: the display can't read its picture during flash writes and would show garbage.
void update_backlight() {
  static int8_t last_night = -1; // -1 = not set yet (setup() already set day brightness)
  static bool last_dark = false;
  const bool dark = cc_ota_active;

  unsigned long seen = last_lighting_time;
  bool night = headlights_on && seen != 0 && (millis() - seen < LIGHTING_TIMEOUT_MS);
  if (last_night == (int8_t)night && dark == last_dark && !backlight_dirty) return;
  last_dark = dark;
  backlight_dirty = false;

  uint8_t pct = dark ? 0 : (uint8_t)(night ? cfg.bl_night : cfg.bl_day);
  set_backlight(pct);
  backlight_pct = pct;
  if (last_night != -1 && last_night != (int8_t)night) Serial.printf("Headlights %s, backlight %d%%\n", night ? "on" : "off", pct);
  last_night = night;
}

// Show/hide an object only when its visibility changes (last: -1 = unknown, 0 = hidden, 1 = shown)
void set_icon_visible(lv_obj_t *obj, bool show, int8_t &last) {
  if (last == (int8_t)show) return;
  if (show) {
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
  }
  last = show;
}

// True if a status was seen on CAN within ICON_TIMEOUT_MS
bool status_recent(const volatile unsigned long &last_seen) {
  return last_seen != 0 && ms_since(last_seen) < ICON_TIMEOUT_MS;
}

// Update status icon visibility
void update_status_icons() {
  static int8_t cruise_shown = -1, tcs_shown = -1, launch_shown = -1;
  static int8_t two_step_shown = -1, exhaust_bypass_shown = -1, peak_recall_shown = -1, logging_shown = -1;
  static const lv_image_dsc_t *peak_recall_src = NULL;

  if (main_screen_loaded_time == 0) {
    return; // Main screen not up yet
  }

  unsigned long now = millis();
  bool startup = (now - main_screen_loaded_time < ICON_STARTUP_SHOW_MS);

  set_icon_visible(cruise_control_img,        startup || cruise_available,                             cruise_shown); // 0x661 Cruise_Enable
  set_icon_visible(tcs_img,                   startup || status_recent(last_tcs_time),            tcs_shown);
  set_icon_visible(launch_img,                startup || status_recent(last_launch_time),         launch_shown);
  set_icon_visible(two_step_img,              startup || status_recent(last_two_step_time),       two_step_shown);
  set_icon_visible(exhaust_bypass_img,        startup || status_recent(last_exhaust_bypass_time), exhaust_bypass_shown);
  set_icon_visible(logging_icon,              startup || status_recent(last_logging_time),        logging_shown);

  // Peak recall icon swaps image between recall and clear modes
  bool show_peak_recall = startup || max_recall_active;
  if (show_peak_recall) {
    const lv_image_dsc_t *src = max_clear_active ? &ClearPeakRecall : &PeakRecall;
    if (src != peak_recall_src) {
      lv_image_set_src(peak_recall_img, src);
      peak_recall_src = src;
    }
  }
  set_icon_visible(peak_recall_img, show_peak_recall, peak_recall_shown);

  // Not in the startup icon check: no logo always means no Wi-Fi
  static int8_t wifi_shown = -1;
  set_icon_visible(wifi_icon, bridge_on() && bridge_wifi() == BR_WIFI_ON, wifi_shown);
}

// Diagnostics: print LVGL pool and internal heap usage every MEM_REPORT_MS (0 = off).
// Runs in the main loop because LVGL is not thread-safe.
#define MEM_REPORT_MS 3000

void report_memory() {
#if MEM_REPORT_MS > 0
  static unsigned long last_report = 0;
  unsigned long now = millis();
  if (now - last_report < MEM_REPORT_MS) return;
  last_report = now;

  lv_mem_monitor_t mon;
  lv_mem_monitor(&mon);
  Serial.printf("MEM: LVGL used %u%% frag %u%% biggest free %u | internal free %u min %u largest %u\n",
                (unsigned)mon.used_pct, (unsigned)mon.frag_pct, (unsigned)mon.free_biggest_size,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

  uint32_t frames, avg_us, max_us;
  lvgl_take_render_stats(&frames, &avg_us, &max_us);
  Serial.printf("RENDER: %lu frames in %u ms, avg %lu us, max %lu us, longest loop gap %lu ms\n", (unsigned long)frames,
                (unsigned)MEM_REPORT_MS, (unsigned long)avg_us, (unsigned long)max_us, (unsigned long)loop_gap_max_ms);
  loop_gap_max_ms = 0;
#endif
}

void loop(void) {
  static unsigned long last_lvgl_time = 0, last_loop_time = 0;
  const unsigned long LVGL_INTERVAL_MS = 16; // Run LVGL at ~60Hz
  
  unsigned long now = millis();
  if (last_loop_time && now - last_loop_time > loop_gap_max_ms) loop_gap_max_ms = now - last_loop_time;
  last_loop_time = now;
  
  // CAN-triggered screen navigation (next screen: bit 4, prev screen: bit 5 of 0x17C byte 1)
  // A press while a warning's alert is up only puts the alert away
  // Held: Next turns the Wi-Fi on or off, as the gauge's own button does; Prev shows the status screen
  static ScreenKey key_next, key_prev;
  const bool keypad = ms_since(last_keypad_time) <= KEYPAD_TIMEOUT_MS;   // Gone quiet: nothing is held
  if (screen_next_pending) {
    screen_next_pending = false;
    screen_key_press(key_next, +1, now);
  }
  if (screen_key_held(key_next, nav_next_down && keypad, now)) bridge_button();
  if (screen_prev_pending) {
    screen_prev_pending = false;
    if (!status_dismiss()) screen_key_press(key_prev, -1, now);   // A press that closed the status doesn't reopen it
  }
  if (screen_key_held(key_prev, nav_prev_down && keypad, now)) status_show();
  
  // Check if odometer display update is pending
  if (odometer_display_pending) {
    odometer_display_pending = false;
    update_odometer_display();
  }
  
  // Buttons: act on the press, not while held. A failed read is skipped, so it can't fake a press.
  if (now - last_button_check >= BUTTON_CHECK_INTERVAL_MS) {
    last_button_check = now;
    uint8_t pressed;
    if (board_read_buttons(&pressed)) {
      const uint8_t hit = pressed & ~buttons_last;
      buttons_last = pressed;
      if (hit) Serial.printf("Button press: 0x%X\n", hit);
      static ScreenKey next;
      if (hit & BTN_NEXT_SCREEN) screen_key_press(next, +1, now);
      if (screen_key_held(next, pressed & BTN_NEXT_SCREEN, now)) bridge_button();
      if (hit & BTN_TRIP_RESET) reset_current_trip();
      // Trip switch: held it shows the status screen, and undoes the press
      static Hold trip;
      if ((hit & BTN_TRIP_SWITCH) && !status_dismiss()) {
        switch_trip_display();
        trip.press(now);
      }
      if (trip.held(pressed & BTN_TRIP_SWITCH, now)) {
        switch_trip_display();
        status_show();
      }
    }
  }
  
  // Update data values: before LVGL, so a new screen is never drawn without them
  update_display_from_can_data();
  update_graphs(ecu_warning_shown);

  // Run LVGL timer handler at consistent intervals
  if (now - last_lvgl_time >= LVGL_INTERVAL_MS) {
    lv_timer_handler();
    last_lvgl_time = now;
  }
  
  // Update status icon visibility
  update_status_icons();
  
  // Update ECU warning display
  update_ecu_warnings();

  // Dim the backlight with the headlights
  update_backlight();

  // The layout's warnings: their screen, their alert
  update_warnings();

  // "Updating firmware" over everything while an update arrives over CAN
  update_ota_overlay();

  // The Wi-Fi as it was at the last power-off, then its box after the button
  start_saved_wifi();
  update_bridge_overlay();

  // The gauge's own state, after a long press of Prev; and its notes for the restart log
  update_status_overlay();
  update_battery_notice();
  restart_log_tick(bridge_on() && bridge_wifi() == BR_WIFI_ON, current_speed_x10 / 10);

  // USB console: the same commands as over CAN
  serial_console();
  
  report_memory();

  // Small delay to prevent CPU hogging, but don't block LVGL timing
  vTaskDelay(pdMS_TO_TICKS(1));
}

// ============================================================================
// WARNINGS (the layout's w lines, Layout.h)
// ============================================================================

// Each warning's state. Main loop only.
static struct { unsigned long since, clear_since; bool active, dismissed; } warn_st[LAYOUT_MAX_WARN];
static int8_t warn_jumped = -1;            // The warning whose screen is shown, or -1
static uint8_t warn_return = NO_SCREEN;    // The screen to go back to when it clears
static lv_obj_t *warn_box[2] = { NULL, NULL }, *warn_text[2] = { NULL, NULL };
static int8_t warn_shown = -1;             // The warning whose alert is up, or -1
#define WARN_CLEAR_MS 1000                 // A warning clears after its condition has been false this long

static bool warn_test(uint8_t op, float v, float lim) { return op == WARN_ABOVE ? v >= lim : v < lim; }

// A button press: put an alert away (true), or nothing to put away (false: the press does what it always does)
bool warn_dismiss() {
  if (warn_shown < 0) return false;
  for (uint8_t i = 0; i < lay.nw; i++) if (warn_st[i].active && lay.w[i].alert) warn_st[i].dismissed = true;
  return true;
}

static void warn_alert(int8_t i) {
  if (i == warn_shown) return;
  if (!warn_box[0]) {
    for (int k = 0; k < 2; k++) {              // One over each gauge (the bezel hides the middle)
      lv_obj_t *b = lv_obj_create(lv_layer_top());
      lv_obj_set_size(b, 348, 238);
      lv_obj_set_pos(b, k ? 582 : 0, 2);
      lv_obj_set_style_bg_color(b, COLOR_WARNING_BG, 0);
      lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
      lv_obj_set_style_border_color(b, COLOR_RED, 0);
      lv_obj_set_style_border_width(b, 4, 0);
      lv_obj_set_style_radius(b, 16, 0);
      lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_t *l = lv_label_create(b);
      lv_obj_set_width(l, 310);
      lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
      lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_style_text_color(l, COLOR_WHITE, 0);
      lv_obj_set_style_text_font(l, &aston_48, 0);
      lv_obj_center(l);
      warn_box[k] = b; warn_text[k] = l;
    }
  }
  for (int k = 0; k < 2; k++) {
    if (i < 0) { lv_obj_add_flag(warn_box[k], LV_OBJ_FLAG_HIDDEN); continue; }
    lv_label_set_text(warn_text[k], lay.w[i].v.title);
    lv_obj_center(warn_text[k]);
    lv_obj_clear_flag(warn_box[k], LV_OBJ_FLAG_HIDDEN);
  }
  warn_shown = i;
}

void update_warnings() {
  static unsigned long last = 0;
  unsigned long now = millis();
  if (warn_reset) {                          // A new layout: start over
    warn_reset = false;
    memset(warn_st, 0, sizeof(warn_st));
    warn_jumped = -1;
    warn_return = NO_SCREEN;
    warn_alert(-1);
  }
  if (now - last < 100 || !main_screen_loaded_time) return;
  last = now;

  bool met[LAYOUT_MAX_WARN] = {};
  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  for (uint8_t i = 0; i < lay.nw; i++) {
    const Warn &w = lay.w[i];
    const SignalState &s = signals[w.v.signal];
    bool m = s.valid && warn_test(w.op, gauge_value(w.v, s.raw), w.lim);
    if (m && w.has_if) {
      const SignalState &c = signals[w.c.signal];
      m = c.valid && warn_test(w.cop, gauge_value(w.c, c.raw), w.clim);
    }
    met[i] = m;
  }
  xSemaphoreGive(display_data_mutex);

  int8_t newly = -1;
  for (uint8_t i = 0; i < lay.nw; i++) {
    auto &st = warn_st[i];
    if (met[i]) {
      st.clear_since = 0;
      if (!st.since) st.since = now;
      if (!st.active && now - st.since >= lay.w[i].ms) {
        st.active = true;
        st.dismissed = false;
        if (newly < 0) newly = i;
        Serial.printf("Warning: %s\n", lay.w[i].v.title);
      }
    } else {
      st.since = 0;
      if (st.active) {
        if (!st.clear_since) st.clear_since = now;
        if (now - st.clear_since >= WARN_CLEAR_MS) { st.active = false; Serial.printf("Warning over: %s\n", lay.w[i].v.title); }
      }
    }
  }

  // Its screen: the first warning in the list wins; back to the screen before once none is left (unless the
  // driver has moved on to another screen meanwhile)
  int8_t want = -1;
  for (uint8_t i = 0; i < lay.nw && want < 0; i++)
    if (warn_st[i].active && lay.w[i].go && screen_available(lay.w[i].screen)) want = i;
  if (want >= 0) {
    bool jump = warn_jumped < 0 || (newly >= 0 && want == newly && want != warn_jumped);
    if (jump && current_screen_mode != lay.w[want].screen) {
      if (warn_jumped < 0) warn_return = current_screen_mode;
      show_screen(lay.w[want].screen);
    }
    if (jump) warn_jumped = want;
  } else if (warn_jumped >= 0) {
    if (current_screen_mode == lay.w[warn_jumped].screen && warn_return != NO_SCREEN && screen_available(warn_return))
      show_screen(warn_return);
    warn_jumped = -1;
    warn_return = NO_SCREEN;
  }

  // The alert: the first active one not put away
  int8_t alert = -1;
  for (uint8_t i = 0; i < lay.nw && alert < 0; i++)
    if (warn_st[i].active && lay.w[i].alert && !warn_st[i].dismissed) alert = i;
  warn_alert(alert);
}

// For "status": the warnings and which are on. Main loop state, read by the console (a snapshot is fine).
static void print_warnings_json(Print &out) {
  out.print(",\"warnings\":[");
  for (uint8_t i = 0; i < lay.nw; i++)
    out.printf("%s{\"text\":\"%s\",\"on\":%s}", i ? "," : "", lay.w[i].v.title, warn_st[i].active ? "true" : "false");
  out.print("]");
  if (warn_shown >= 0 && warn_shown < lay.nw) out.printf(",\"alert\":\"%s\"", lay.w[warn_shown].v.title);
}

// A black box over one gauge (the bezel hides the middle), with centred text
static lv_obj_t *gauge_box(bool right, int line_space, lv_obj_t **label) {
  lv_obj_t *box = lv_obj_create(lv_layer_top());
  lv_obj_set_size(box, 348, 238);
  lv_obj_set_pos(box, right ? 582 : 0, 2);
  lv_obj_set_style_bg_color(box, COLOR_BLACK, 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(box, COLOR_WHITE, 0);
  lv_obj_set_style_border_width(box, 2, 0);
  lv_obj_set_style_radius(box, 12, 0);
  lv_obj_set_style_pad_all(box, 4, 0);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
  *label = lv_label_create(box);
  lv_obj_set_style_text_color(*label, COLOR_WHITE, 0);
  lv_obj_set_style_text_font(*label, &aston_28, 0);
  lv_obj_set_style_text_align(*label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_line_space(*label, line_space, 0);
  return box;
}

// ============================================================================
// FIRMWARE UPDATE OVERLAY
// ============================================================================

// Shown on the top layer while an update arrives over CAN (CanConf.h sets cc_ota_*), and while the gauge
// restarts into it. Main loop only (LVGL).
void update_ota_overlay() {
  static lv_obj_t *box = NULL, *label = NULL;
  static int16_t shown = -1;  // -1 hidden, 0-100 percent, 101 restarting

  int16_t want = cc_ota_restarting ? 101 : cc_ota_active ? cc_ota_pct : -1;
  if (want == shown) return;
  if (!box) box = gauge_box(false, 12, &label);
  if (want < 0) {
    lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
  } else {
    char text[40];
    if (want > 100) snprintf(text, sizeof(text), "Restarting...");
    else snprintf(text, sizeof(text), "Updating firmware\n%d%%", want);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    lv_obj_move_foreground(box);                // Over a warning's alert, too
    lv_obj_clear_flag(box, LV_OBJ_FLAG_HIDDEN);
  }
  shown = want;
}

// ============================================================================
// WI-FI BUTTON AND BOX
// ============================================================================
// Main loop only (LVGL). The box shows after the button, never while driving.

#define BRIDGE_BOX_MS 120000               // Time to type the password; it also goes when a computer connects
#define BRIDGE_NOTE_MS 3000
static unsigned long bridge_box_until = 0; // 0 = no box
static const char *bridge_note = NULL;     // A short message instead of the network and password

static void bridge_show(const char *note, unsigned long ms) {
  bridge_note = note;
  bridge_box_until = millis() + ms;
  if (!bridge_box_until) bridge_box_until = 1;
}

// Above the gauge's own network: also why it isn't the home network
static const char *bridge_own_text() {
  if (!wifi_home_get().use) return "Wi-Fi on";
  const char *why = bridge_home_why();
  return !strcmp(why, "wrong password") ? "Home password wrong" : !strcmp(why, "not found") ? "Home Wi-Fi not found" : "Home Wi-Fi failed";
}

static bool car_moving() { return current_speed_x10 >= 10; }   // 1 mph

bool bridge_box_dismiss() {
  if (!bridge_box_until) return false;
  bridge_box_until = 0;
  return true;
}

// The button was held.
void bridge_button() {
  if (cc_ota_active || cc_ota_restarting) return;
  status_dismiss();
  char on[] = "bridge on", off[] = "bridge off";
  if (bridge_on()) {
    run_command(off, Serial);
    bridge_show("Wi-Fi off", BRIDGE_NOTE_MS);
  } else {
    run_command(on, Serial);
    if (bridge_on() && car_moving()) bridge_show("Wi-Fi turning on", BRIDGE_NOTE_MS);
    else if (bridge_on()) bridge_show(NULL, BRIDGE_BOX_MS);
    else bridge_show("Wi-Fi could not start", BRIDGE_NOTE_MS);
  }
}

// Once, a while after the main screen comes up, so the radio doesn't compete with the boot animation or the icon check.
void start_saved_wifi() {
  static bool done = false;
  if (done || !main_screen_loaded_time || millis() - main_screen_loaded_time < WIFI_START_MS) return;
  done = true;
  char on[] = "bridge on";
  if (!bridge_on() && bridge_start_saved()) run_command(on, Serial);
}

void update_bridge_overlay() {
  static lv_obj_t *box = NULL, *label = NULL;
  static char shown[128] = "";

  if (bridge_box_until && !bridge_note) {
    if (bridge_wifi() == BR_WIFI_FAILED) bridge_show("Wi-Fi could not start", BRIDGE_NOTE_MS);
    else if (car_moving() || !bridge_on()) bridge_box_until = 0;
    else if (bridge_connected()) bridge_show("Computer connected", BRIDGE_NOTE_MS);
  }
  if (bridge_box_until && (int32_t)(millis() - bridge_box_until) >= 0) bridge_box_until = 0;

  char text[sizeof(shown)] = "";
  if (bridge_box_until) {
    if (bridge_note) strlcpy(text, bridge_note, sizeof(text));
    else if (bridge_wifi() != BR_WIFI_ON) strlcpy(text, wifi_home_get().use ? "Joining home Wi-Fi..." : "Wi-Fi starting...", sizeof(text));
    else if (bridge_home()) snprintf(text, sizeof(text), "Home Wi-Fi on\n%s\n%s", bridge_network(), bridge_address());
    else snprintf(text, sizeof(text), "%s\n%s\nPassword\n%s", bridge_own_text(), bridge_network(), bridge_password());
  }
  if (!strcmp(text, shown)) return;
  strlcpy(shown, text, sizeof(shown));
  if (!box) box = gauge_box(false, 12, &label);
  if (!text[0]) { lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN); return; }
  lv_label_set_text(label, text);
  lv_obj_center(label);
  lv_obj_move_foreground(box);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_HIDDEN);
}

// ============================================================================
// STATUS SCREEN
// ============================================================================
// The gauge's own state over both gauges, after a long press of the keypad's Prev or the Trip switch button: the last
// restart on the left, Wi-Fi, battery, CAN and memory on the right. Main loop only (LVGL).

#define STATUS_MS 120000                   // Time to type the password
static unsigned long status_until = 0;     // 0 = not shown

bool status_dismiss() {
  if (!status_until) return false;
  status_until = 0;
  return true;
}

// A button press puts any box away
bool box_dismiss() {
  const bool status = status_dismiss(), wifi = bridge_box_dismiss(), batt = battery_dismiss();
  return status || wifi || batt;
}

void status_show() {
  if (cc_ota_active || cc_ota_restarting) return;
  bridge_box_dismiss();
  status_until = millis() + STATUS_MS;
  if (!status_until) status_until = 1;
}

// frames_s: -1 = not measured yet
static void status_right_text(char *out, size_t n, int32_t frames_s) {
  char wifi[128], batt[24] = "Battery --", can[32] = "CAN --";
  if (!bridge_on()) strlcpy(wifi, "Wi-Fi off", sizeof(wifi));
  else if (bridge_wifi() != BR_WIFI_ON) strlcpy(wifi, "Wi-Fi starting...", sizeof(wifi));
  else if (bridge_home()) snprintf(wifi, sizeof(wifi), "Home Wi-Fi%s\n%s\n%s", bridge_connected() ? ", app connected" : " on", bridge_network(), bridge_address());
  else snprintf(wifi, sizeof(wifi), "%s\n%s\n%s%s", bridge_connected() ? "Wi-Fi on, app connected" : bridge_own_text(), bridge_network(),
                car_moving() || strlen(bridge_password()) > 14 ? "" : "Password ",
                car_moving() ? "(password when parked)" : bridge_password());
  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  const bool known = signals[SIG_BATTERY].valid;
  const int v = signals[SIG_BATTERY].raw;
  xSemaphoreGive(display_data_mutex);
  if (known) snprintf(batt, sizeof(batt), "Battery %d.%d V", v / 10, v % 10);
  if (frames_s == 0) strlcpy(can, "CAN nothing received", sizeof(can));
  if (frames_s > 0) snprintf(can, sizeof(can), "CAN %ld frames/s", (long)frames_s);
  snprintf(out, n, "%s\n%s\n%s\nMemory free %u KB", wifi, batt, can, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}

void update_status_overlay() {
  static lv_obj_t *box[2] = { NULL, NULL }, *label[2] = { NULL, NULL };
  static bool shown = false;
  static unsigned long drawn = 0;
  static uint32_t rx = 0;
  const unsigned long now = millis();

  // An alert or an update needs the screen more
  if (status_until && ((int32_t)(now - status_until) >= 0 || warn_shown >= 0 || cc_ota_active || cc_ota_restarting)) status_until = 0;
  if (!status_until) {
    if (shown) for (int k = 0; k < 2; k++) lv_obj_add_flag(box[k], LV_OBJ_FLAG_HIDDEN);
    shown = false;
    return;
  }
  if (shown && now - drawn < 1000) return;
  const uint32_t total = can_rx_total;
  const int32_t rate = shown ? (int32_t)((uint64_t)(total - rx) * 1000 / (now - drawn)) : -1;   // Needs a second
  rx = total;
  char text[256];
  for (int k = 0; k < 2; k++) {
    if (!box[k]) box[k] = gauge_box(k == 1, 4, &label[k]);
    if (k) status_right_text(text, sizeof(text), rate); else restart_log_text(text, sizeof(text));
    lv_label_set_text(label[k], text);
    lv_obj_center(label[k]);
    if (!shown) { lv_obj_move_foreground(box[k]); lv_obj_clear_flag(box[k], LV_OBJ_FLAG_HIDDEN); }
  }
  shown = true;
  drawn = now;
}

// ============================================================================
// LOW BATTERY NOTICE
// ============================================================================
// A box over the left gauge when the battery (0x649) stays below a setting: batt_low with the engine off (it has been
// drained: the gauge restarts when it dips further), batt_run_low with it running (it isn't charging). It goes after
// a while or with a button press, and comes back every few minutes while it lasts. Main loop only (LVGL).

#define BATT_LOW_MS 10000                  // Low for this long first: longer than the starter runs
#define BATT_SHOW_MS 15000
#define BATT_AGAIN_MS 300000
#define BATT_RPM 400                       // The engine runs: above cranking speed
#define BATT_CHARGE_MS 20000               // After a start, time for the alternator to bring the voltage up
static unsigned long batt_until = 0;       // 0 = no box

bool battery_dismiss() {
  if (!batt_until) return false;
  batt_until = 0;
  return true;
}

void update_battery_notice() {
  static lv_obj_t *box = NULL, *label = NULL;
  static unsigned long last = 0, since = 0, run_since = 0, shown_at = 0;
  static uint8_t kind = 0, shown_kind = 0;   // 0 not low, 1 engine off, 2 engine running
  static bool up = false;
  const unsigned long now = millis();
  if (!main_screen_loaded_time || (up == (batt_until != 0) && now - last < 100)) return;   // Put away: at once
  last = now;

  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  const bool known = signals[SIG_BATTERY].valid;
  const int v = signals[SIG_BATTERY].raw;    // x0.1 V
  xSemaphoreGive(display_data_mutex);
  const unsigned long seen = last_rpm_time;
  const bool running = seen && ms_since(last_rpm_time) < CAN_DATA_TIMEOUT_MS && engine_rpm >= BATT_RPM;
  if (!running) run_since = 0; else if (!run_since) run_since = now;
  const bool settled = running && now - run_since >= BATT_CHARGE_MS;
  const float limit = !running ? cfg.batt_low : settled ? cfg.batt_run_low : 0;
  const uint8_t k = known && v < (int)lroundf(limit * 10) ? (running ? 2 : 1) : 0;
  if (k != kind) { kind = k; since = now; if (batt_until && k != shown_kind) batt_until = 0; }

  // Whatever else is on the screen needs it more
  const bool busy = warn_shown >= 0 || ecu_warning_shown || status_until || bridge_box_until || cc_ota_active || cc_ota_restarting;
  if (busy) batt_until = 0;
  else if (kind && !batt_until && now - since >= BATT_LOW_MS && (kind != shown_kind || now - shown_at >= BATT_AGAIN_MS)) {
    shown_kind = kind;
    shown_at = now;
    batt_until = now + BATT_SHOW_MS;
    if (!batt_until) batt_until = 1;
    Serial.printf("Battery low: %d.%d V, engine %s\n", v / 10, v % 10, running ? "running" : "off");
  }
  if (batt_until && (int32_t)(now - batt_until) >= 0) batt_until = 0;

  if (!batt_until) {
    if (up) lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
    up = false;
    return;
  }
  static int drawn = -1;
  if (up && v == drawn) return;
  drawn = v;
  if (!box) box = gauge_box(false, 12, &label);
  char text[48];
  snprintf(text, sizeof(text), "%s\n%d.%d V\n%s", kind == 2 ? "Battery not charging" : "Battery low", v / 10, v % 10,
           kind == 2 ? "Engine running" : "Engine off");
  lv_label_set_text(label, text);
  lv_obj_center(label);
  if (!up) { lv_obj_move_foreground(box); lv_obj_clear_flag(box, LV_OBJ_FLAG_HIDDEN); }
  up = true;
}

// ============================================================================
// CONSOLE (USB serial and CAN)
// ============================================================================

// Commands, one per line. Over CAN the AstoCAN Config app sends the same lines (CanConf.h: run_command()).
//   help | version | status [json] | config [json] | set [<setting> <value>] | reset <setting>|all
//   layout [...] (Layout.h) | screen [<n>] | canconf [...] | wifi [...] (WifiHome.h) | bridge [...] (Bridge.h) | restart

static void print_value(Print &out, float v, uint8_t decimals) {
  if (decimals) out.printf("%.*f", decimals, v); else out.printf("%d", (int)lroundf(v));
}

// Every gauge value (scaled as on screen), plus odometer, trips, screen and backlight.
static void print_status(Print &out, bool json) {
  // A snapshot of the layout's gauges (the layout changes only holding the mutex). Commands run one at a time.
  static struct { char title[LAYOUT_TITLE_MAX]; uint8_t screen, decimals; bool valid; float value; const char *text; } g[2 * LAYOUT_MAX_SCREENS];
  uint8_t ng = 0;
  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  for (uint8_t m = 0; m < lay.n; m++) {
    const Gauge *two[2] = { &lay.s[m].left, &lay.s[m].right };
    for (int k = 0; k < 2; k++) {
      const SignalState &sig = signals[two[k]->signal];
      strlcpy(g[ng].title, two[k]->title, sizeof(g[ng].title));
      g[ng].screen = m;
      g[ng].decimals = two[k]->decimals;
      g[ng].valid = sig.valid;
      g[ng].value = gauge_value(*two[k], sig.raw);
      g[ng].text = sig.valid ? gauge_text(*two[k], sig.raw) : NULL;   // Points into BUILTINS or the layout: stays valid
      ng++;
    }
  }
  xSemaphoreGive(display_data_mutex);
  portENTER_CRITICAL(&odometer_mux);
  uint32_t odo = odometer_miles, t1 = trip_miles, t2 = trip2_miles;
  portEXIT_CRITICAL(&odometer_mux);
  unsigned long seen = last_lighting_time;
  bool night = headlights_on && seen != 0 && (millis() - seen < LIGHTING_TIMEOUT_MS);

  const uint32_t missed = can_initiated ? can_missed_count() : 0;   // JSON "overflows", as the app knows it
#if BOARD_HAS_CAN2
  uint32_t can2_missed = 0, can2_errors = 0;
#endif
  if (json) {
    out.printf("{\"fw\":\"%s\",\"up\":%lu,\"screen\":%u,\"screens\":%u,\"odometer\":%.2f,\"trip1\":%.2f,\"trip2\":%.2f,"
               "\"headlights\":%s,\"backlight\":%u,\"can\":{\"on\":%s,\"rx\":%lu,\"overflows\":%lu,\"busErrors\":%lu},\"values\":[",
               FW_VERSION_STR, millis() / 1000, (unsigned)current_screen_mode, (unsigned)(ng / 2), odo / 100.0, t1 / 100.0, t2 / 100.0,
               night ? "true" : "false", (unsigned)backlight_pct, can_initiated ? "true" : "false",
               (unsigned long)can_rx_total, (unsigned long)missed, (unsigned long)can_bus_errors);
    for (uint8_t i = 0; i < ng; i++) {
      out.printf("%s{\"title\":\"%s\",\"screen\":%u,\"value\":", i ? "," : "", g[i].title, g[i].screen);
      if (g[i].valid) print_value(out, g[i].value, g[i].decimals); else out.print("null");
      if (g[i].text) out.printf(",\"text\":\"%s\"", g[i].text);
      out.print("}");
    }
    out.print("]");
    print_warnings_json(out);
#if BOARD_HAS_CAN2
    can2_counts(&can2_missed, &can2_errors);
    out.printf(",\"can2\":{\"on\":%s,\"rx\":%lu,\"overflows\":%lu,\"busErrors\":%lu}", can2_started ? "true" : "false",
               (unsigned long)can2_rx_total, (unsigned long)can2_missed, (unsigned long)can2_errors);
#endif
    out.println("}");
    return;
  }
  out.printf("Aston Gauge %s, up %lu s, screen %u\n", FW_VERSION_STR, millis() / 1000, (unsigned)current_screen_mode);
  out.printf("Odometer %.2f mi, trip 1 %.2f, trip 2 %.2f\n", odo / 100.0, t1 / 100.0, t2 / 100.0);
  out.printf("Backlight %u %% (%s)\n", (unsigned)backlight_pct, night ? "headlights on" : "day");
  out.printf("CAN %s: %lu frames, %lu missed, %lu bus errors\n", can_initiated ? "on" : "starting",
             (unsigned long)can_rx_total, (unsigned long)missed, (unsigned long)can_bus_errors);
#if BOARD_HAS_CAN2
  can2_counts(&can2_missed, &can2_errors);
  out.printf("CAN2 %s: %lu frames, %lu overflows, %lu bus errors\n", can2_started ? "listening" : "starting",
             (unsigned long)can2_rx_total, (unsigned long)can2_missed, (unsigned long)can2_errors);
#endif
  for (uint8_t i = 0; i < ng; i++) {
    out.printf("  %u %-12s ", g[i].screen, g[i].title);
    if (!g[i].valid) out.print("--");
    else if (g[i].text) out.print(g[i].text);
    else print_value(out, g[i].value, g[i].decimals);
    out.println();
  }
}

static void print_config(Print &out, bool json) {
  if (json) {
    out.print("{\"fw\":\"" FW_VERSION_STR "\",\"settings\":[");
    for (uint8_t i = 0; i < NUM_CFG_ITEMS; i++) {
      const CfgItem &c = CFG_ITEMS[i];
      out.printf("%s{\"key\":\"%s\",\"value\":", i ? "," : "", c.key);
      print_value(out, *c.value, c.decimals);
      out.printf(",\"default\":");
      print_value(out, c.def, c.decimals);
      out.printf(",\"min\":%g,\"max\":%g,\"decimals\":%u,\"unit\":\"%s\",\"label\":\"%s\"}", c.lo, c.hi, c.decimals, c.unit, c.what);
    }
    out.println("]}");
    return;
  }
  for (uint8_t i = 0; i < NUM_CFG_ITEMS; i++) {
    const CfgItem &c = CFG_ITEMS[i];
    out.printf("  %-14s ", c.key);
    print_value(out, *c.value, c.decimals);
    out.printf(" %s  (%s; default ", c.unit, c.what);
    print_value(out, c.def, c.decimals);
    out.println(")");
  }
}

static const CfgItem *find_cfg(const char *key) {
  for (uint8_t i = 0; i < NUM_CFG_ITEMS; i++) if (!strcmp(CFG_ITEMS[i].key, key)) return &CFG_ITEMS[i];
  return NULL;
}

static bool save_cfg(const CfgItem &c, float v) {
  Preferences p;
  if (!p.begin("gcfg", false)) return false;
  bool ok = p.putFloat(c.key, v) == sizeof(float);
  p.end();
  if (ok) {
    *c.value = v;
    cfg_changed = true;
    backlight_dirty = true;
  }
  return ok;
}

void command(char *line, Print &out) {
  char *save = NULL;
  char *cmd = strtok_r(line, " \t", &save);
  if (!cmd) return;
  char *a = strtok_r(NULL, " \t", &save);
  char *rest = strtok_r(NULL, "", &save);
  if (rest) while (*rest == ' ' || *rest == '\t') rest++;

  if (!strcmp(cmd, "help") || !strcmp(cmd, "?")) {
    out.println("Aston Gauge " FW_VERSION_STR " commands:\n"
                "  status [json]            live values, odometer, trips, backlight, CAN counters\n"
                "  config [json]            settings (backlight, color thresholds)\n"
                "  set <setting> <value>    change a setting (kept in flash); 'set' alone lists them\n"
                "  reset <setting>|all      back to the default\n"
                "  layout [show|keys|...]   the screens and what they show ('layout help')\n"
                "  screen [<n>]             the screen shown, or show screen n\n"
                "  wifi [on|off]            Wi-Fi (remembered): state, network, password\n"
                "  wifi home|own|forget     join a home network: wifi home \"<name>\" \"<password>\"\n"
                "  bridge                   the app's connection over Wi-Fi: on with the Wi-Fi\n"
                "  restarts [clear]         why the gauge last started, and the battery before\n"
                "  version | canconf [...] | restart");
  } else if (!strcmp(cmd, "version")) {
    out.println("Aston Gauge " FW_VERSION_STR " (board: " BOARD_NAME ")");
  } else if (!strcmp(cmd, "status")) {
    print_status(out, a && !strcmp(a, "json"));
  } else if (!strcmp(cmd, "config") || (!strcmp(cmd, "set") && !a)) {
    print_config(out, a && !strcmp(a, "json"));
  } else if (!strcmp(cmd, "set")) {
    const CfgItem *c = find_cfg(a);
    if (!c) { out.printf("no setting '%s' ('set' lists them)\n", a); return; }
    if (!rest || !*rest) { out.printf("set %s <%g..%g>\n", c->key, c->lo, c->hi); return; }
    char *end = NULL;
    float v = strtof(rest, &end);
    if (end == rest || v < c->lo || v > c->hi) { out.printf("%s must be %g to %g\n", c->key, c->lo, c->hi); return; }
    if (!save_cfg(*c, v)) { out.println("flash write failed"); return; }
    out.printf("%s = ", c->key); print_value(out, v, c->decimals); out.printf(" %s\n", c->unit);
  } else if (!strcmp(cmd, "reset")) {
    if (!a) { out.println("reset <setting>|all"); return; }
    bool all = !strcmp(a, "all");
    const CfgItem *one = all ? NULL : find_cfg(a);
    if (!all && !one) { out.printf("no setting '%s'\n", a); return; }
    for (uint8_t i = 0; i < NUM_CFG_ITEMS; i++) {
      const CfgItem &c = CFG_ITEMS[i];
      if ((all || &c == one) && !save_cfg(c, c.def)) { out.println("flash write failed"); return; }
    }
    out.println(all ? "all settings back to their defaults" : "back to its default");
  } else if (!strcmp(cmd, "layout")) {
    cmd_layout(a, rest, out);
  } else if (!strcmp(cmd, "screen")) {
    if (a) {
      long n;
      if (!whole(a, 0, lay.n - 1, &n)) { out.printf("screen 0 to %u\n", (unsigned)(lay.n - 1)); return; }
      screen_goto = n;
      out.printf("screen %ld: %s / %s\n", n, lay.s[n].left.title, lay.s[n].right.title);
    } else {
      uint8_t m = current_screen_mode;
      out.printf("screen %u of %u: %s / %s\n", (unsigned)m, (unsigned)lay.n, lay.s[m].left.title, lay.s[m].right.title);
    }
  } else if (!strcmp(cmd, "canconf")) {
    cmd_canconf(a, rest, out);
  } else if (!strcmp(cmd, "wifi")) {
    // One switch for the Wi-Fi and the bridge, remembered (Bridge.h)
    if (a && (!strcmp(a, "on") || !strcmp(a, "off"))) cmd_bridge(a, rest, out);
    else cmd_wifi(a, rest, out);
  } else if (!strcmp(cmd, "restarts")) {
    cmd_restarts(a, out);
  } else if (!strcmp(cmd, "bridge")) {
    cmd_bridge(a, rest, out);
  } else if (!strcmp(cmd, "restart")) {
    out.println("restarting");
    request_save();
    delay(300);
    ESP.restart();
  } else {
    out.printf("unknown command '%s' (help lists them)\n", cmd);
  }
}

// USB serial: collect a line, run it.
void serial_console() {
  static char line[160];
  static uint8_t len = 0;
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\r' || ch == '\n') {
      if (len) { line[len] = 0; run_command(line, Serial); len = 0; }
    } else if (len < sizeof(line) - 1) {
      line[len++] = ch;
    }
  }
}
