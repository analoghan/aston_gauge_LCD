#pragma once
#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_rgb.h"

#include "LVGL_Driver.h"
#include "I2C_Driver.h"

#include "TCA9554PWR.h"

#define LCD_CLK_PIN           2
#define LCD_MOSI_PIN          1 
#define LCD_BACKLIGHT_PIN     6

// Backlight
#define frequency             20000     // PWM frequency
#define resolution            10        // PWM resolution ratio     MAX:13
#define backlight_max         100       // set_backlight() input range: 0-100


// Panel: HD371001C40 3.7" bar (Adafruit 5799), ST7701S. 240x960 visible, but the controller
// scans 360x960: the leftmost 120 columns are hidden overscan (see DISPLAY_OFFSET_X in LVGL_Driver.cpp).
// Timing per the panel's timing diagram (360x960, pulse width 8, porches 20 both ways), which
// matches Arduino_GFX's HD371001C40 settings.
//
// PANEL_TIMING_LEGACY = 1 restores the old 960x960 scan (offset 632/26) if the new timing misbehaves.
#define PANEL_TIMING_LEGACY                       0

#if PANEL_TIMING_LEGACY
#define ESP_PANEL_LCD_WIDTH                       (960)
#define ESP_PANEL_LCD_HEIGHT                      (960)
#define ESP_PANEL_LCD_RGB_TIMING_FREQ_HZ          (12 * 1000 * 1000)   // ~12 Hz refresh at 960x960
#define ESP_PANEL_LCD_RGB_BOUNCE_BUF_SIZE         (9600)               // 960 * 10
#else
#define ESP_PANEL_LCD_WIDTH                       (360)
#define ESP_PANEL_LCD_HEIGHT                      (960)
// Refresh rate = pclk / ((360+48) * (960+48)) = pclk / 411264:
//   12 MHz = 29 Hz, 18 MHz = 44 Hz, 21 MHz = 51 Hz, 24 MHz = 58 Hz.
// Higher needs more PSRAM bandwidth. If the image drifts, tears or shows noise, step back down.
#define ESP_PANEL_LCD_RGB_TIMING_FREQ_HZ          (18 * 1000 * 1000)   // 24 MHz tested: board failed to boot/display
#define ESP_PANEL_LCD_RGB_BOUNCE_BUF_SIZE         (3600)               // 360 * 10; 360*960 / 3600 = 96 (must be even)
#endif

#define ESP_PANEL_LCD_COLOR_BITS                  (16)
#define ESP_PANEL_LCD_RGB_PIXEL_BITS              (16)    // 24 | 16
#define ESP_PANEL_LCD_RGB_DATA_WIDTH              (16)
#define ESP_PANEL_LCD_RGB_TIMING_HPW              (8)
#define ESP_PANEL_LCD_RGB_TIMING_HBP              (20)
#define ESP_PANEL_LCD_RGB_TIMING_HFP              (20)
#define ESP_PANEL_LCD_RGB_TIMING_VPW              (8)
#define ESP_PANEL_LCD_RGB_TIMING_VBP              (20)
#define ESP_PANEL_LCD_RGB_TIMING_VFP              (20)
#define ESP_PANEL_LCD_RGB_FRAME_BUF_NUM           (1)     // LVGL_Driver.cpp draws straight into this one framebuffer
// Bounce buffer (ESP_PANEL_LCD_RGB_BOUNCE_BUF_SIZE above): width * height must equal size * N, N even.


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//////////////////// Please update the following configuration according to your board spec ////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#define ESP_PANEL_LCD_PIN_NUM_RGB_HSYNC           (38)
#define ESP_PANEL_LCD_PIN_NUM_RGB_VSYNC           (39)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DE              (40)
#define ESP_PANEL_LCD_PIN_NUM_RGB_PCLK            (41)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA0           (42)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA1           (45)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA2           (48)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA3           (47)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA4           (21)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA5           (14)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA6           (13)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA7           (12)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA8           (11)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA9           (10)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA10          (9)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA11          (46)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA12          (3)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA13          (17)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA14          (18)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DATA15          (8)
#define ESP_PANEL_LCD_PIN_NUM_RGB_DISP            (-1)

extern esp_lcd_panel_handle_t panel_handle;
void st7701_init();

void lcd_init();
void lcd_add_window(uint16_t Xstart, uint16_t Xend, uint16_t Ystart, uint16_t Yend, uint8_t *color);

// backlight
void backlight_init();
void set_backlight(uint8_t light);  