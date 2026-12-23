#include "GaugeBoard.h"

#if GAUGE_BOARD == GAUGE_BOARD_REV_A
// ---- rev A: everything is on the module's own pins ------------------------------------------------------------------

static const uint8_t BTN_PINS[BTN_COUNT] = { PIN_SW_NEXT_SCREEN, PIN_SW_TRIP_RESET, PIN_SW_TRIP_SWITCH, PIN_SW_AUX };

void board_init() {
  // Levels first, so neither line glitches low when it becomes an output. This also takes them from UART0.
  digitalWrite(PIN_LCD_CS, HIGH);
  digitalWrite(PIN_LCD_RST, HIGH);
  pinMode(PIN_LCD_CS, OUTPUT);
  pinMode(PIN_LCD_RST, OUTPUT);
  digitalWrite(PIN_LCD_CS, HIGH);
  digitalWrite(PIN_LCD_RST, HIGH);
  for (uint8_t i = 0; i < BTN_COUNT; i++) pinMode(BTN_PINS[i], INPUT);   // pulled up and filtered on the board
}

void board_ready() {}

bool board_read_buttons(uint8_t *pressed) {
  uint8_t p = 0;
  for (uint8_t i = 0; i < BTN_COUNT; i++) if (digitalRead(BTN_PINS[i]) == LOW) p |= 1 << i;
  *pressed = p;
  return true;
}

void board_lcd_reset(bool active)  { digitalWrite(PIN_LCD_RST, active ? LOW : HIGH); }
void board_lcd_select(bool active) { digitalWrite(PIN_LCD_CS, active ? LOW : HIGH); }

#else
// ---- original board: TCA9554 expander over I2C ----------------------------------------------------------------------
#include "I2C_Driver.h"
#include "TCA9554PWR.h"

static bool tca_present = false;   // answered at boot; skip all access if not

void board_init() {
  i2c_init();
  Serial.println("Scanning for TCA9554...");
  for (int attempt = 0; attempt < 10; attempt++) {
    if (i2c_scan_address(TCA9554_ADDRESS)) {
      tca_present = true;
      break;
    }
    delay(50);
  }
  if (!tca_present) {
    Serial.println("TCA9554 not detected! Skipping expander init.");
  } else {
    // P5-P8 are inputs (bits 4-7 = 1), the others outputs (0)
    tca9554pwr_init(0xF0);
    Serial.println("TCA9554 initialized with P5-P8 as inputs");
  }
}

void board_ready() { if (tca_present) set_exio(EXIO_PIN4, Low); }

bool board_read_buttons(uint8_t *pressed) {
  uint8_t levels;
  if (!tca_present || !i2c_read(TCA9554_ADDRESS, TCA9554_INPUT_REG, &levels, 1)) return false;
  *pressed = (uint8_t)(~levels) >> 4;   // P5-P8 = bits 4-7, low while pressed
  return true;
}

void board_lcd_reset(bool active)  { set_exio(EXIO_PIN1, active ? Low : High); }
void board_lcd_select(bool active) { set_exio(EXIO_PIN3, active ? Low : High); }
#endif
