#pragma once

#include <lvgl.h>
#include <esp_heap_caps.h>
#include "Display_ST7701.h"

#define LCD_WIDTH                     ESP_PANEL_LCD_WIDTH
#define LCD_HEIGHT                    ESP_PANEL_LCD_HEIGHT
#define BUFFER_FACTOR                 8                        // Draw buffer = 1/BUFFER_FACTOR of the 960x240 screen
                                                                // 5 = ~92KB, 8 = ~58KB, 10 = ~46KB (internal RAM)
                                                                // 8 here, not 5: linking Wi-Fi in (WifiTest.h) takes ~36KB of it

void lvgl_flush_callback(lv_display_t *disp, const lv_area_t *area, uint8_t *color_p);
void lvgl_init(void);

// Frames rendered, and their average and worst render+flush time, since the last call (then resets).
void lvgl_take_render_stats(uint32_t *frames, uint32_t *avg_us, uint32_t *max_us);