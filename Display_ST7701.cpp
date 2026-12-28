#include "Display_ST7701.h"  
#include "driver/gpio.h"
#include <Preferences.h>

esp_lcd_panel_handle_t panel_handle = NULL;

static uint32_t pclk_mhz = ESP_PANEL_LCD_RGB_TIMING_FREQ_HZ / 1000000;
static const uint32_t DEFAULT_LINES = ESP_PANEL_LCD_RGB_BOUNCE_BUF_SIZE / ESP_PANEL_LCD_WIDTH;
static uint32_t bounce_lines = DEFAULT_LINES;

// Each divides the panel's 960 rows into an even number of pieces, as the driver needs.
static bool bounce_lines_ok(uint32_t n) { return n == 10 || n == 15 || n == 20; }

bool lcd_set_pclk_mhz(uint32_t mhz) {
  if (mhz < LCD_PCLK_MIN_MHZ || mhz > LCD_PCLK_MAX_MHZ) return false;
  if (esp_lcd_rgb_panel_set_pclk(panel_handle, mhz * 1000000) != ESP_OK) return false;
  pclk_mhz = mhz;
  return true;
}

uint32_t lcd_pclk_mhz() { return pclk_mhz; }
uint32_t lcd_bounce_lines() { return bounce_lines; }

bool lcd_save_bounce_lines(uint32_t lines) {
  if (!bounce_lines_ok(lines)) return false;
  Preferences p;
  if (!p.begin("disp", false)) return false;
  const bool ok = p.putUInt("lines", lines) == sizeof(uint32_t);
  p.end();
  return ok;
}
      
spi_device_handle_t SPI_handle = NULL;     
void st7701_write_command(uint8_t cmd) {
  spi_transaction_t spi_tran = {
    .cmd = 0,
    .addr = cmd,
    .length = 0,
    .rxlength = 0,
  };
  spi_device_transmit(SPI_handle, &spi_tran);
}

void st7701_write_data(uint8_t data) {
  spi_transaction_t spi_tran = {
    .cmd = 1,
    .addr = data,
    .length = 0,
    .rxlength = 0,
  };
  spi_device_transmit(SPI_handle, &spi_tran);
}

void st7701_cs_en(){
  board_lcd_select(true);
  delay(10);
}

void st7701_cs_dis(){
  board_lcd_select(false);
  delay(10);
}

void st7701_reset(){
  board_lcd_reset(true);
  delay(10);
  board_lcd_reset(false);
  delay(50);
}

void st7701_init() {
  spi_bus_config_t buscfg = {
    .mosi_io_num = LCD_MOSI_PIN,
    .miso_io_num = -1,
    .sclk_io_num = LCD_CLK_PIN,
    .quadwp_io_num = -1,
    .quadhd_io_num = -1,
    .max_transfer_sz = 64,
  };

  spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO);
  spi_device_interface_config_t devcfg = {
    .command_bits = 1,
    .address_bits = 8,
    .mode = SPI_MODE0,
    .clock_speed_hz = LCD_SPI_HZ,
    .spics_io_num = -1,                      
    .queue_size = 1,
  };
  spi_bus_add_device(SPI2_HOST, &devcfg, &SPI_handle);            

  st7701_cs_en();

  st7701_write_command(0xff);
  st7701_write_data(0x77);
  st7701_write_data(0x01);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x13);
  st7701_write_command(0xef);
  st7701_write_data(0x08);
  st7701_write_command(0xff);
  st7701_write_data(0x77);
  st7701_write_data(0x01);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x10);
  st7701_write_command(0xc0);
  st7701_write_data(0x77);
  st7701_write_data(0x00);
  st7701_write_command(0xc1);
  st7701_write_data(0x11);
  st7701_write_data(0x0c);
  st7701_write_command(0xc2);
  st7701_write_data(0x07);
  st7701_write_data(0x02);
  st7701_write_command(0xcc);
  st7701_write_data(0x30);
  st7701_write_command(0xB0);
  st7701_write_data(0x06);
  st7701_write_data(0xCF);
  st7701_write_data(0x14);
  st7701_write_data(0x0C);
  st7701_write_data(0x0F);
  st7701_write_data(0x03);
  st7701_write_data(0x00);
  st7701_write_data(0x0A);
  st7701_write_data(0x07);
  st7701_write_data(0x1B);
  st7701_write_data(0x03);
  st7701_write_data(0x12);
  st7701_write_data(0x10);
  st7701_write_data(0x25);
  st7701_write_data(0x36);
  st7701_write_data(0x1E);
  st7701_write_command(0xB1);
  st7701_write_data(0x0C);
  st7701_write_data(0xD4);
  st7701_write_data(0x18);
  st7701_write_data(0x0C);
  st7701_write_data(0x0E);
  st7701_write_data(0x06);
  st7701_write_data(0x03);
  st7701_write_data(0x06);
  st7701_write_data(0x08);
  st7701_write_data(0x23);
  st7701_write_data(0x06);
  st7701_write_data(0x12);
  st7701_write_data(0x10);
  st7701_write_data(0x30);
  st7701_write_data(0x2F);
  st7701_write_data(0x1F);
  st7701_write_command(0xff);
  st7701_write_data(0x77);
  st7701_write_data(0x01);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x11);
  st7701_write_command(0xb0);
  st7701_write_data(0x73);
  st7701_write_command(0xb1);
  st7701_write_data(0x7C);
  st7701_write_command(0xb2);
  st7701_write_data(0x83);
  st7701_write_command(0xb3);
  st7701_write_data(0x80);
  st7701_write_command(0xb5);
  st7701_write_data(0x49);
  st7701_write_command(0xb7);
  st7701_write_data(0x87);
  st7701_write_command(0xb8);
  st7701_write_data(0x33);
  st7701_write_command(0xb9);
  st7701_write_data(0x10);
  st7701_write_data(0x1f);
  st7701_write_command(0xbb);
  st7701_write_data(0x03);
  st7701_write_command(0xc1);
  st7701_write_data(0x08);
  st7701_write_command(0xc2);
  st7701_write_data(0x08);
  st7701_write_command(0xd0);
  st7701_write_data(0x88);
  st7701_write_command(0xe0);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x02);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x0c);
  st7701_write_command(0xe1);
  st7701_write_data(0x05);
  st7701_write_data(0x96);
  st7701_write_data(0x07);
  st7701_write_data(0x96);
  st7701_write_data(0x06);
  st7701_write_data(0x96);
  st7701_write_data(0x08);
  st7701_write_data(0x96);
  st7701_write_data(0x00);
  st7701_write_data(0x44);
  st7701_write_data(0x44);
  st7701_write_command(0xe2);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x03);
  st7701_write_data(0x03);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x02);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x02);
  st7701_write_data(0x00);
  st7701_write_command(0xe3);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x33);
  st7701_write_data(0x33);
  st7701_write_command(0xe4);
  st7701_write_data(0x44);
  st7701_write_data(0x44);
  st7701_write_command(0xe5);
  st7701_write_data(0x0d);
  st7701_write_data(0xd4);
  st7701_write_data(0x28);
  st7701_write_data(0x8c);
  st7701_write_data(0x0f);
  st7701_write_data(0xd6);
  st7701_write_data(0x28);
  st7701_write_data(0x8c);
  st7701_write_data(0x09);
  st7701_write_data(0xd0);
  st7701_write_data(0x28);
  st7701_write_data(0x8c);
  st7701_write_data(0x0b);
  st7701_write_data(0xd2);
  st7701_write_data(0x28);
  st7701_write_data(0x8c);
  st7701_write_command(0xe6);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x33);
  st7701_write_data(0x33);
  st7701_write_command(0xe7);
  st7701_write_data(0x44);
  st7701_write_data(0x44);
  st7701_write_command(0xe8);
  st7701_write_data(0x0e);
  st7701_write_data(0xd5);
  st7701_write_data(0x28);
  st7701_write_data(0x8c);
  st7701_write_data(0x10);
  st7701_write_data(0xd7);
  st7701_write_data(0x28);
  st7701_write_data(0x8c);
  st7701_write_data(0x0a);
  st7701_write_data(0xd1);
  st7701_write_data(0x28);
  st7701_write_data(0x8c);
  st7701_write_data(0x0c);
  st7701_write_data(0xd3);
  st7701_write_data(0x28);
  st7701_write_data(0x8c);
  st7701_write_command(0xeb);
  st7701_write_data(0x00);
  st7701_write_data(0x01);
  st7701_write_data(0xe4);
  st7701_write_data(0xe4);
  st7701_write_data(0x44);
  st7701_write_data(0x00);
  st7701_write_command(0xed);
  st7701_write_data(0xf3);
  st7701_write_data(0xc1);
  st7701_write_data(0xba);
  st7701_write_data(0x0f);
  st7701_write_data(0x66);
  st7701_write_data(0x77);
  st7701_write_data(0x44);
  st7701_write_data(0x55);
  st7701_write_data(0x55);
  st7701_write_data(0x44);
  st7701_write_data(0x77);
  st7701_write_data(0x66);
  st7701_write_data(0xf0);
  st7701_write_data(0xab);
  st7701_write_data(0x1c);
  st7701_write_data(0x3f);
  st7701_write_command(0xef);
  st7701_write_data(0x10);
  st7701_write_data(0x0d);
  st7701_write_data(0x04);
  st7701_write_data(0x08);
  st7701_write_data(0x3f);
  st7701_write_data(0x1f);
  st7701_write_command(0xff);
  st7701_write_data(0x77);
  st7701_write_data(0x01);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x13);
  st7701_write_command(0xe8);
  st7701_write_data(0x00);
  st7701_write_data(0x0e);
  st7701_write_command(0x11);
  delay(120);
  st7701_write_command(0xe8);
  st7701_write_data(0x00);
  st7701_write_data(0x0c);
  delay(10);
  st7701_write_command(0xe8);
  st7701_write_data(0x40);
  st7701_write_data(0x00);
  st7701_write_command(0xff);
  st7701_write_data(0x77);
  st7701_write_data(0x01);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_data(0x00);
  st7701_write_command(0x36);  // MADCTL - Memory Access Control
  st7701_write_data(0x00);     // 0x00 = no rotation (default)
  st7701_write_command(0x3A);
  st7701_write_data(0x66);
  st7701_write_command(0x29);
  delay(20);
  
  st7701_cs_dis();

#if GAUGE_BOARD == GAUGE_BOARD_REV_A
  // The SPI clock and data are also LCD_B0 and LCD_B1: give the pins back before the RGB peripheral takes them
  spi_bus_remove_device(SPI_handle);
  SPI_handle = NULL;
  spi_bus_free(SPI2_HOST);
#endif

  //  RGB
  esp_lcd_rgb_panel_config_t rgb_config = {
    .clk_src = LCD_RGB_CLK_SRC,
    .timings =  {
      .pclk_hz = ESP_PANEL_LCD_RGB_TIMING_FREQ_HZ,
      .h_res = ESP_PANEL_LCD_WIDTH,
      .v_res = ESP_PANEL_LCD_HEIGHT,
      .hsync_pulse_width = ESP_PANEL_LCD_RGB_TIMING_HPW,
      .hsync_back_porch = ESP_PANEL_LCD_RGB_TIMING_HBP,
      .hsync_front_porch = ESP_PANEL_LCD_RGB_TIMING_HFP,
      .vsync_pulse_width = ESP_PANEL_LCD_RGB_TIMING_VPW,
      .vsync_back_porch = ESP_PANEL_LCD_RGB_TIMING_VBP,
      .vsync_front_porch = ESP_PANEL_LCD_RGB_TIMING_VFP,
      .flags = {
        .hsync_idle_low = 0,
        .vsync_idle_low = 0,
        .de_idle_high = 0,
        .pclk_active_neg = false,
        .pclk_idle_high = 0,
      },
    },
    .data_width = ESP_PANEL_LCD_RGB_DATA_WIDTH,
    .num_fbs = ESP_PANEL_LCD_RGB_FRAME_BUF_NUM,
    .bounce_buffer_size_px = ESP_PANEL_LCD_RGB_BOUNCE_BUF_SIZE,
    .hsync_gpio_num = (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_HSYNC,
    .vsync_gpio_num = (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_VSYNC,
    .de_gpio_num = (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DE,
    .pclk_gpio_num = (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_PCLK,
    .disp_gpio_num = (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DISP,
    .data_gpio_nums = {
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA0,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA1,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA2,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA3,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA4,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA5,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA6,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA7,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA8,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA9,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA10,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA11,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA12,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA13,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA14,
      (gpio_num_t)ESP_PANEL_LCD_PIN_NUM_RGB_DATA15,
    },
    .flags = {
      .disp_active_low = 0,
      .refresh_on_demand = 0,
      .fb_in_psram = true,
      .double_fb = false,
      .no_fb = 0,
      .bb_invalidate_cache = 0,
    },
  };
  Preferences p;
  if (p.begin("disp", true)) {
    const uint32_t n = p.getUInt("lines", DEFAULT_LINES);
    if (bounce_lines_ok(n)) bounce_lines = n;
    p.end();
  }
  rgb_config.bounce_buffer_size_px = bounce_lines * ESP_PANEL_LCD_WIDTH;
  if (esp_lcd_new_rgb_panel(&rgb_config, &panel_handle) != ESP_OK && bounce_lines != DEFAULT_LINES) {
    bounce_lines = DEFAULT_LINES;                 // not enough internal RAM for the larger buffers
    rgb_config.bounce_buffer_size_px = ESP_PANEL_LCD_RGB_BOUNCE_BUF_SIZE;
    esp_lcd_new_rgb_panel(&rgb_config, &panel_handle);
  }
  esp_lcd_panel_reset(panel_handle);
  esp_lcd_panel_init(panel_handle);
}

void lcd_init() {
  st7701_reset();
  st7701_init();
  backlight_init();
}

void lcd_add_window(uint16_t Xstart, uint16_t Xend, uint16_t Ystart, uint16_t Yend, uint8_t *color) {
  Xend = Xend + 1;
  Yend = Yend + 1;
  if (Xend >= ESP_PANEL_LCD_WIDTH)
    Xend = ESP_PANEL_LCD_WIDTH;
  if (Yend >= ESP_PANEL_LCD_HEIGHT)
    Yend = ESP_PANEL_LCD_HEIGHT;
  
  // Validate coordinates before calling draw_bitmap
  if (Xstart >= Xend || Ystart >= Yend) {
    return; // Skip invalid coordinates
  }
   
  esp_lcd_panel_draw_bitmap(panel_handle, Xstart, Ystart, Xend, Yend, color);
}

void backlight_init() {
  ledcAttach(LCD_BACKLIGHT_PIN, frequency, resolution);  
}

void set_backlight(uint8_t light) {
  if (light > backlight_max) {
    light = backlight_max;
  }

  // Scale 0-100 to the full PWM range (10-bit = 0-1023). This used to scale to 0-255,
  // so set_backlight(100) only reached ~25% duty.
  uint32_t backlight = ((uint32_t)light * ((1u << resolution) - 1)) / backlight_max;
  ledcWrite(LCD_BACKLIGHT_PIN, backlight);
}


