// ---------------------------------------------------------------------------
// Graphs and bars: a value's last 10 seconds, or where it is on its scale, under its number
// ---------------------------------------------------------------------------
// Which gauges have one, and the scale: Gauge.graph_lo / graph_hi (Layout.h: graph=<low>:<high>; the AFRs by default).
// Every gauge of the layout with a graph is recorded all the time, so its past is there when its screen is shown.
// A point is the lowest or highest reading since the last point if they are far apart, or else the newest: a spike
// between two points isn't lost. No data leaves a gap.
//
// Bars (Layout.h: bar=) use the same place: zones in the number's colors with a marker, or a bar that fills if the value
// has no limits, or a small bar for each cylinder's knock retard. A tick shows the peak; for a value that's only bad
// when low (oil pressure), the lowest with the engine running. During peak recall they show the peak, as the number does.
//
// Main loop only (LVGL); the readings come from signals[], holding display_data_mutex. The pictures and the points are
// in PSRAM. Included from the sketch.
#pragma once
#include <esp_heap_caps.h>

static const int      GR_POINTS = 97;              // 96 steps of 104 ms = 10 s
static const uint32_t GR_MS     = 104;
static const int      GR_STEP   = 3;               // pixels from point to point
static const int      GR_W      = (GR_POINTS - 1) * GR_STEP + 1, GR_H = 74;
static const int      GR_Y      = 122, GR_X[2] = { 30, 612 };          // under the titles
static const int      GR_VALUE_Y = 68, GR_VALUE_Y_PLAIN = 110;         // the number, with and without a graph
static const float    GR_SPREAD = 0.05f;           // lowest and highest further apart than this part of the scale: a spike
static const uint16_t GR_LIMIT_COLOR = 0x5ACB;     // grey

struct GrPoint { float v; uint16_t color; bool ok; };
struct GrMem {
  GrPoint  pt[2 * LAYOUT_MAX_SCREENS][GR_POINTS];  // [2 * screen + side], a ring: gr_head is the oldest
  uint16_t px[2][GR_H * GR_W];
  float    low[2 * LAYOUT_MAX_SCREENS];            // Bars: the lowest value with the engine running
  bool     low_ok[2 * LAYOUT_MAX_SCREENS];
};
static GrMem *gr_mem = NULL;
static int    gr_head = 0;
static volatile bool gr_redraw = true;             // a new screen or layout: don't wait for the next point

static const Gauge &gr_gauge(int slot) { return slot & 1 ? lay.s[slot / 2].right : lay.s[slot / 2].left; }

static const uint32_t BAR_RUN_MS  = 10000;         // Lowest values count from this long after the engine started
static const int      BAR_RPM     = 400;           // ...running faster than the starter turns it

// A new point for every graph. Holding display_data_mutex.
static void gr_record(uint32_t now) {
  static uint32_t run_since = 0;
  const uint32_t seen = last_rpm_time;             // before the clock: another task writes it
  if (!seen || (uint32_t)(millis() - seen) > CAN_DATA_TIMEOUT_MS || engine_rpm < BAR_RPM) run_since = 0;
  else if (!run_since) run_since = now ? now : 1;
  const bool running = run_since && now - run_since >= BAR_RUN_MS;
  const int16_t forget = bar_low_forget;
  bar_low_forget = -1;
  if (forget >= 0 && forget < lay.n) gr_mem->low_ok[2 * forget] = gr_mem->low_ok[2 * forget + 1] = false;

  for (int slot = 0; slot < 2 * lay.n; slot++) {
    const Gauge &g = gr_gauge(slot);
    const SignalState &s = signals[g.signal];
    if (gauge_has_picture(g) && g.bar && running && s.valid) {
      const float v = gauge_value(g, s.fresh ? s.lo : s.raw);
      if (!gr_mem->low_ok[slot] || v < gr_mem->low[slot]) gr_mem->low[slot] = v;
      gr_mem->low_ok[slot] = true;
    }
    if (!gauge_has_graph(g)) continue;
    GrPoint &p = gr_mem->pt[slot][gr_head], &before = gr_mem->pt[slot][(gr_head + GR_POINTS - 1) % GR_POINTS];
    p.ok = s.valid;
    if (!s.valid) continue;
    int32_t raw = s.raw;                           // nothing new since the last point: it still holds
    if (s.fresh) {
      const float lo = gauge_value(g, s.lo), hi = gauge_value(g, s.hi), from = before.ok ? before.v : gauge_value(g, s.raw);
      if (fabsf(hi - lo) > GR_SPREAD * (g.graph_hi - g.graph_lo)) raw = fabsf(hi - from) > fabsf(lo - from) ? s.hi : s.lo;
    }
    p.v = gauge_value(g, raw);
    p.color = lv_color_to_u16(gauge_color(g, raw));
  }
  for (int i = 0; i < SIG_TOTAL; i++) signals[i].fresh = false;
  gr_head = (gr_head + 1) % GR_POINTS;
}

// part: 0-256, how much of the pixel the line covers
static void gr_blend(uint16_t &px, uint16_t color, int part) {
  auto mix = [&](int shift, int mask) {
    const int a = (px >> shift) & mask, b = (color >> shift) & mask;
    return (a + (((b - a) * part) >> 8)) << shift;
  };
  px = mix(11, 31) | mix(5, 63) | mix(0, 31);
}

static void gr_draw(int side, int slot) {
  const Gauge &g = gr_gauge(slot);
  const GrPoint *ring = gr_mem->pt[slot];
  uint16_t *px = gr_mem->px[side];
  auto row = [&](float v) {                        // the middle of the line, which is 2 pixels thick
    const float part = (v - g.graph_lo) / (g.graph_hi - g.graph_lo);
    return 1.0f + (1.0f - (part < 0 ? 0 : part > 1 ? 1 : part)) * (GR_H - 2);
  };
  memset(px, 0, sizeof(gr_mem->px[side]));

  float limit[2];
  const int limits = gauge_limits(g, limit);
  for (int i = 0; i < limits; i++) {
    if (limit[i] <= g.graph_lo || limit[i] >= g.graph_hi) continue;
    uint16_t *line = px + (int)row(limit[i]) * GR_W;
    for (int x = 0; x < GR_W; x++) line[x] = GR_LIMIT_COLOR;
  }

  auto at = [&](int i) -> const GrPoint & { return ring[(gr_head + i) % GR_POINTS]; };
  for (int x = 0; x < GR_W; x++) {
    // The rows the line passes from half a pixel before this column to half a pixel after it
    float top = GR_H, bottom = -1;
    for (int k = -1; k <= 1; k++) {
      const float u = (x + 0.5f * k) / GR_STEP;
      if (u < 0 || u > GR_POINTS - 1) continue;
      const int i = (int)u;
      const float f = u - i;
      const GrPoint &a = at(i);
      if (!a.ok || (f > 0 && !at(i + 1).ok)) continue;
      const float r = f > 0 ? row(a.v) * (1 - f) + row(at(i + 1).v) * f : row(a.v);
      if (r < top) top = r;
      if (r > bottom) bottom = r;
    }
    if (bottom < 0) continue;                      // a gap
    top -= 1; bottom += 1;
    const uint16_t color = at((x + GR_STEP / 2) / GR_STEP).color;
    for (int y = top < 0 ? 0 : (int)top; y < GR_H && y < bottom; y++) {
      const float cover = (bottom < y + 1 ? bottom : y + 1) - (top > y ? top : y);
      if (cover > 0) gr_blend(px[y * GR_W + x], color, (int)(cover * 256));
    }
  }
}

// ---- bars -------------------------------------------------------------------------------------------------------

static const int BAR_TOP = 18, BAR_BOTTOM = 38, BAR_TICK = 8;      // rows; ticks and the marker stick out this far

static void bar_rect(uint16_t *px, int x, int y, int w, int h, uint32_t rgb) {
  const uint16_t c = lv_color_to_u16(lv_color_hex(rgb));
  for (int r = y < 0 ? 0 : y; r < y + h && r < GR_H; r++)
    for (int i = x < 0 ? 0 : x; i < x + w && i < GR_W; i++) px[r * GR_W + i] = c;
}

// The number's color at v, in the middle of a zone
static uint32_t bar_color(const Gauge &g, float v) {
  const lv_color_t c = gauge_color_at(g, v, g.mul != 0 ? (v - g.add) / g.mul : v);
  return ((uint32_t)c.red << 16) | (c.green << 8) | c.blue;
}

// What a bar shows, in pixels: drawn again only when this changes
struct BarLook {
  int      slot;
  int16_t  now, tick;                              // columns (knock: unused); -1: none
  int16_t  limit[2];
  int16_t  cyl[KNOCK_CYLINDERS];                   // heights
  uint16_t red;                                    // bit per cylinder
  uint32_t zone[3];                                // the number's color in each zone
  bool     knock, low;
};

static int bar_at(const Gauge &g, float v, int size) {   // 0 to size - 1
  const float part = (v - g.graph_lo) / (g.graph_hi - g.graph_lo);
  return (int)lroundf((part > 0 ? part < 1 ? part : 1 : 0) * (size - 1));        // not a number: 0
}

static void bar_look(int slot, BarLook &b) {
  const Gauge &g = gr_gauge(slot);
  memset(&b, 0, sizeof(b));
  b.slot = slot;
  b.now = b.tick = b.limit[0] = b.limit[1] = -1;
  b.knock = g.b && g.signal == SIG_KNOCK_RETARD;

  float at[2], lim[2];
  int n = 0;
  const int have = gauge_limits(g, at);
  if (have == 2 && at[1] < at[0]) { const float t = at[0]; at[0] = at[1]; at[1] = t; }
  for (int i = 0; i < have; i++) if (at[i] > g.graph_lo && at[i] < g.graph_hi) { b.limit[n] = bar_at(g, at[i], b.knock ? GR_H - 2 : GR_W); lim[n++] = at[i]; }
  for (int z = 0; z <= n; z++) b.zone[z] = bar_color(g, ((z ? lim[z - 1] : g.graph_lo) + (z < n ? lim[z] : g.graph_hi)) / 2);

  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  const SignalState &s = signals[g.signal];
  const bool recall = max_recall_active, ok = recall ? s.last_update != 0 : s.valid;
  if (b.knock) {
    for (int i = 0; ok && i < KNOCK_CYLINDERS; i++) {
      const int32_t raw = recall ? knock_peaks[i] : knock_trim[i];
      if (raw) b.cyl[i] = bar_at(g, gauge_value(g, raw), GR_H - 1);
      if (bar_color(g, gauge_value(g, raw)) == 0xFF0000) b.red |= 1 << i;
    }
  } else {
    if (ok) b.now = bar_at(g, gauge_value(g, recall ? s.max : s.raw), GR_W);
    b.low = n && b.zone[0] == 0xFF0000 && b.zone[n] != 0xFF0000;
    if (b.low) { if (gr_mem->low_ok[slot]) b.tick = bar_at(g, gr_mem->low[slot], GR_W); }
    else if (s.last_update) b.tick = bar_at(g, gauge_value(g, s.max), GR_W);
  }
  xSemaphoreGive(display_data_mutex);
}

static void bar_draw(int side, const BarLook &b) {
  const Gauge &g = gr_gauge(b.slot);
  uint16_t *px = gr_mem->px[side];
  memset(px, 0, sizeof(gr_mem->px[side]));
  const int tick_y = BAR_TOP - BAR_TICK, tick_h = BAR_BOTTOM - BAR_TOP + 2 * BAR_TICK;

  if (b.knock) {                                   // four, a gap, four
    const int w = 28, step = 35, gap = 16;
    for (int i = 0; i < KNOCK_CYLINDERS; i++) {
      const int x = i * step + (i >= KNOCK_CYLINDERS / 2 ? gap : 0);
      bar_rect(px, x, GR_H - 3, w, 3, 0x5A5A5A);
      bar_rect(px, x, GR_H - b.cyl[i], w, b.cyl[i], b.red >> i & 1 ? 0xFF0000 : 0xFFFFFF);
    }
    for (int i = 0; i < 2; i++) if (b.limit[i] >= 0) bar_rect(px, 0, GR_H - 1 - b.limit[i], GR_W, 1, 0xA05050);
    return;
  }

  if (b.limit[0] < 0) {                            // no limits: it fills
    const bool both = g.graph_lo < 0 && g.graph_hi > 0;
    const int zero = both ? bar_at(g, 0, GR_W) : 0;
    bar_rect(px, 0, BAR_TOP, GR_W, BAR_BOTTOM - BAR_TOP, 0x2A2A2A);
    if (b.now >= zero) bar_rect(px, zero, BAR_TOP, b.now - zero + (both ? 0 : 1), BAR_BOTTOM - BAR_TOP, 0xFFFFFF);
    else if (b.now >= 0) bar_rect(px, b.now, BAR_TOP, zero - b.now, BAR_BOTTOM - BAR_TOP, 0x7A90A8);
    if (both) bar_rect(px, zero - 1, tick_y, 3, tick_h, 0xFFFFFF);
    if (b.tick > zero + 1) bar_rect(px, b.tick - 1, tick_y, 3, tick_h, 0xFF0000);
    return;
  }

  int from = 0;
  for (int z = 0; z < 3; z++) {
    const int to = z < 2 && b.limit[z] >= 0 ? b.limit[z] : GR_W;
    const uint32_t c = b.zone[z];
    bar_rect(px, from, BAR_TOP, to - from - (to < GR_W ? 1 : 0), BAR_BOTTOM - BAR_TOP,
             c == 0xFF0000 ? 0x8C0000 : c == 0x0000FF ? 0x003C78 : c == 0x00FF00 ? 0x006400 : 0x4A4A4A);
    if (to == GR_W) break;
    from = to + 2;
  }
  if (b.tick >= 0) bar_rect(px, b.tick - 1, tick_y, 2, tick_h, 0xA0A0A0);
  if (b.now >= 0) {
    const int x = b.now < 3 ? 0 : b.now > GR_W - 4 ? GR_W - 6 : b.now - 3;
    bar_rect(px, x - 1, tick_y - 2, 8, tick_h + 4, 0);      // a dark edge, so it stands out on any zone
    bar_rect(px, x, tick_y - 2, 6, tick_h + 4, 0xFFFFFF);
  }
}

// ---- both -------------------------------------------------------------------------------------------------------

// Every pass of the loop, after update_display_from_can_data() and before LVGL draws. warning: the ECU's warning text is
// up, in the same place.
void update_graphs(bool warning) {
  static lv_image_dsc_t dsc[2];
  static lv_obj_t *img[2] = { NULL, NULL };
  static bool shown[2] = { false, false };
  static uint32_t last = 0;
  if (!gr_mem) {
    static bool tried = false;
    if (tried) return;
    tried = true;
    gr_mem = (GrMem *)heap_caps_calloc(1, sizeof(GrMem), MALLOC_CAP_SPIRAM);
    if (!gr_mem) { Serial.println("No memory for the graphs"); return; }
    for (int k = 0; k < 2; k++) {
      dsc[k].header.magic = LV_IMAGE_HEADER_MAGIC;
      dsc[k].header.cf = LV_COLOR_FORMAT_RGB565;
      dsc[k].header.w = GR_W;
      dsc[k].header.h = GR_H;
      dsc[k].header.stride = GR_W * 2;
      dsc[k].data_size = sizeof(gr_mem->px[k]);
      dsc[k].data = (const uint8_t *)gr_mem->px[k];
      img[k] = lv_image_create(main_scr);
      lv_image_set_src(img[k], &dsc[k]);
      lv_obj_set_pos(img[k], GR_X[k], GR_Y);
      lv_obj_add_flag(img[k], LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (gr_forget) {                                 // a new layout: its gauges' past isn't known
    gr_forget = false;
    memset(gr_mem->pt, 0, sizeof(gr_mem->pt));
    memset(gr_mem->low_ok, 0, sizeof(gr_mem->low_ok));
  }

  const uint32_t now = millis();
  bool draw = gr_redraw;
  const bool fresh = draw;                         // a new screen or layout
  gr_redraw = false;
  if (now - last >= GR_MS) {
    last = now - last < 5 * GR_MS ? last + GR_MS : now;    // in step, unless the loop was held up for long
    xSemaphoreTake(display_data_mutex, portMAX_DELAY);
    gr_record(now);
    xSemaphoreGive(display_data_mutex);
    draw = true;
  }

  const uint8_t mode = current_screen_mode < lay.n ? current_screen_mode : 0;
  for (int k = 0; k < 2; k++) {
    const int slot = 2 * mode + k;
    const Gauge &g = gr_gauge(slot);
    const bool picture = gauge_has_picture(g), show = picture && !warning;
    if (draw) lv_obj_set_y(k ? right_label_value : left_label_value, picture ? GR_VALUE_Y : GR_VALUE_Y_PLAIN);
    if (show && (draw || !shown[k])) {
      static BarLook looks[2];
      BarLook look;
      if (g.bar) bar_look(slot, look);
      if (!g.bar) {
        gr_draw(k, slot);
        looks[k].slot = -1;
        lv_obj_invalidate(img[k]);
      } else if (!shown[k] || fresh || memcmp(&look, &looks[k], sizeof(look))) {
        bar_draw(k, look);
        memcpy(&looks[k], &look, sizeof(look));
        lv_obj_invalidate(img[k]);
      }
    }
    if (show == shown[k]) continue;
    if (show) lv_obj_clear_flag(img[k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(img[k], LV_OBJ_FLAG_HIDDEN);
    shown[k] = show;
  }
}
