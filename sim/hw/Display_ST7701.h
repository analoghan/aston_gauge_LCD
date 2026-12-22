// Gauge preview (sim/): stand-in for Display_ST7701.h. The panel is a 960x240 framebuffer the page draws.
#pragma once
#include <stdint.h>
#include "I2C_Driver.h"
#include "TCA9554PWR.h"
void lcd_init(void);
void set_backlight(uint8_t light);   // 0-100, as on the gauge
