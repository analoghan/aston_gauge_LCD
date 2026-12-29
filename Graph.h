// ---------------------------------------------------------------------------
// Graphs: a value's last 10 seconds, under its number
// ---------------------------------------------------------------------------
// Which gauges have one, and the scale: Gauge.graph_lo / graph_hi (Layout.h: graph=<low>:<high>; the AFRs by default).
// Every gauge of the layout with a graph is recorded all the time, so its past is there when its screen is shown.
// A point is the lowest or highest reading since the last point if they are far apart, or else the newest: a spike
// between two points isn't lost. No data leaves a gap.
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
};
static GrMem *gr_mem = NULL;
static int    gr_head = 0;
static volatile bool gr_redraw = true;             // a new screen or layout: don't wait for the next point

static const Gauge &gr_gauge(int slot) { return slot & 1 ? lay.s[slot / 2].right : lay.s[slot / 2].left; }

// A new point for every graph. Holding display_data_mutex.
static void gr_record() {
  for (int slot = 0; slot < 2 * lay.n; slot++) {
    const Gauge &g = gr_gauge(slot);
    if (!gauge_has_graph(g)) continue;
    const SignalState &s = signals[g.signal];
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
  }

  const uint32_t now = millis();
  bool draw = gr_redraw;
  gr_redraw = false;
  if (now - last >= GR_MS) {
    last = now - last < 5 * GR_MS ? last + GR_MS : now;    // in step, unless the loop was held up for long
    xSemaphoreTake(display_data_mutex, portMAX_DELAY);
    gr_record();
    xSemaphoreGive(display_data_mutex);
    draw = true;
  }

  const uint8_t mode = current_screen_mode < lay.n ? current_screen_mode : 0;
  for (int k = 0; k < 2; k++) {
    const int slot = 2 * mode + k;
    const bool graph = gauge_has_graph(gr_gauge(slot)), show = graph && !warning;
    if (draw) lv_obj_set_y(k ? right_label_value : left_label_value, graph ? GR_VALUE_Y : GR_VALUE_Y_PLAIN);
    if (show && (draw || !shown[k])) {
      gr_draw(k, slot);
      lv_obj_invalidate(img[k]);
    }
    if (show == shown[k]) continue;
    if (show) lv_obj_clear_flag(img[k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(img[k], LV_OBJ_FLAG_HIDDEN);
    shown[k] = show;
  }
}
