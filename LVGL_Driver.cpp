/*****************************************************************************
  | File        :   LVGL_Driver.c
  
  | help        : 
    The provided LVGL library file must be installed first
******************************************************************************/
#include "LVGL_Driver.h"
#include "lvgl_private.h"  // lv_draw_buf_handlers_t fields

// LVGL draws the UI landscape, as it is seen in the car: 960 wide, 240 tall. The panel is
// mounted sideways, so the flush callback rotates each area into the panel's framebuffer.
// (Drawing landscape and rotating once is far cheaper than rotating every label.)
#define LVGL_WIDTH  960
#define LVGL_HEIGHT 240

// Physical display offset (where to position the virtual display on the physical panel).
// The panel scans 360 columns; the first 120 are hidden overscan, so the visible 240 start at 120.
// If the image is shifted on the glass, adjust these.
#if PANEL_TIMING_LEGACY
#define DISPLAY_OFFSET_X 632  // found by trial with the old 960x960 scan
#define DISPLAY_OFFSET_Y 26
#else
#define DISPLAY_OFFSET_X 120  // short axis of the panel (up/down as mounted)
#define DISPLAY_OFFSET_Y 26   // long axis (left/right as mounted); larger moves the UI right
#endif

// Size of the draw buffer in BYTES (RGB565 = 2 bytes/pixel). LVGL 9's lv_display_set_buffers takes bytes.
#define LVGL_BUF_BYTES ((LVGL_WIDTH * LVGL_HEIGHT * 2) / BUFFER_FACTOR)

// One draw buffer in internal RAM. The flush finishes before returning (it copies straight
// into the framebuffer), so a second buffer would never be drawn into while the first is sent.
static lv_color_t* buf1 = NULL;

// The panel's framebuffer in PSRAM (ESP_PANEL_LCD_WIDTH x ESP_PANEL_LCD_HEIGHT, RGB565).
static uint16_t* panel_fb = NULL;

// Layer buffers (used for opacity effects such as the boot fade-in) can be tens of KB. LVGL
// allocates these from its fixed 64KB pool by default, where they can fail and leave things
// undrawn. Allocate them from PSRAM instead; extra bytes leave room for LVGL to align the pointer.
static void *psram_draw_buf_malloc(size_t size, lv_color_format_t color_format) {
  LV_UNUSED(color_format);
  return heap_caps_malloc(size + LV_DRAW_BUF_ALIGN - 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void psram_draw_buf_free(void *buf) {
  heap_caps_free(buf);
}

// Render timing: from LVGL starting to draw a frame to the end of its flush. Main loop only.
static uint32_t render_start_us = 0;
static bool render_in_progress = false;
static uint32_t render_count = 0;
static uint64_t render_total_us = 0;
static uint32_t render_max_us = 0;

static void render_timing_cb(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_RENDER_START) {
    render_start_us = micros();
    render_in_progress = true;
  } else if (code == LV_EVENT_REFR_READY && render_in_progress) {  // REFR_READY also fires with nothing drawn
    uint32_t elapsed = micros() - render_start_us;
    render_in_progress = false;
    render_count++;
    render_total_us += elapsed;
    if (elapsed > render_max_us) render_max_us = elapsed;
  }
}

void lvgl_take_render_stats(uint32_t *frames, uint32_t *avg_us, uint32_t *max_us) {
  *frames = render_count;
  *avg_us = render_count ? (uint32_t)(render_total_us / render_count) : 0;
  *max_us = render_max_us;
  render_count = 0;
  render_total_us = 0;
  render_max_us = 0;
}

/* Flush callback: rotate the rendered landscape area into the panel framebuffer.
 * As mounted, the panel's rows run left to right and its columns run bottom to top, so
 * logical pixel (X, Y) goes to panel row X + DISPLAY_OFFSET_Y, column (239 - Y) + DISPLAY_OFFSET_X.
 * Each panel row is written left to right so PSRAM writes stay sequential. The RGB driver reads
 * the framebuffer through the CPU cache (bounce buffers), so no cache flush is needed. */
void lvgl_flush_callback(lv_display_t *disp, const lv_area_t *area, uint8_t *color_p) {
  if (panel_fb) {
    const uint16_t *src = (const uint16_t *)color_p;
    const int32_t src_stride = lv_draw_buf_width_to_stride(lv_area_get_width(area), LV_COLOR_FORMAT_RGB565) / 2;
    const int32_t h = lv_area_get_height(area);

    for (int32_t x = area->x1; x <= area->x2; x++) {
      int32_t row = x + DISPLAY_OFFSET_Y;
      if (row >= ESP_PANEL_LCD_HEIGHT) break;  // past the end of the glass

      uint16_t *dst = panel_fb + row * ESP_PANEL_LCD_WIDTH + DISPLAY_OFFSET_X + (LVGL_HEIGHT - 1 - area->y2);
      const uint16_t *s = src + (h - 1) * src_stride + (x - area->x1);  // bottom of this logical column
      for (int32_t i = 0; i < h; i++) {
        *dst++ = *s;
        s -= src_stride;
      }
    }
  }
  lv_display_flush_ready(disp);
}

/* Initialize LVGL: landscape UI, one partial draw buffer, rotated flush into the panel framebuffer */
void lvgl_init(void) {
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });  // LVGL needs milliseconds, not RTOS ticks

  lv_draw_buf_handlers_t *handlers = lv_draw_buf_get_handlers();
  handlers->buf_malloc_cb = psram_draw_buf_malloc;
  handlers->buf_free_cb = psram_draw_buf_free;
  
  if (esp_lcd_rgb_panel_get_frame_buffer(panel_handle, 1, (void **)&panel_fb) != ESP_OK || !panel_fb) {
    printf("Panel framebuffer not available, nothing will be drawn!\n");
    panel_fb = NULL;
  }

  buf1 = (lv_color_t*)heap_caps_aligned_alloc(32, LVGL_BUF_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!buf1) {
    printf("LVGL buffer allocation failed!\n");
    return;
  }

  lv_display_t *disp_drv = lv_display_create(LVGL_WIDTH, LVGL_HEIGHT);
  lv_display_set_buffers(disp_drv, buf1, NULL, LVGL_BUF_BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);

  /* Set flush callback */
  lv_display_set_flush_cb(disp_drv, lvgl_flush_callback);

  lv_display_add_event_cb(disp_drv, render_timing_cb, LV_EVENT_RENDER_START, NULL);
  lv_display_add_event_cb(disp_drv, render_timing_cb, LV_EVENT_REFR_READY, NULL);
}