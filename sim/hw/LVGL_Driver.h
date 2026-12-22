// Gauge preview (sim/): stand-in for LVGL_Driver.h. Same LVGL display set-up as the gauge (960x240 landscape,
// RGB565, partial draw buffer of 1/5 of the screen); the flush fills the page's framebuffer instead of the panel.
#pragma once
#include <lvgl.h>
#include <esp_heap_caps.h>
#include "Display_ST7701.h"
void lvgl_init(void);
void lvgl_take_render_stats(uint32_t *frames, uint32_t *avg_us, uint32_t *max_us);
