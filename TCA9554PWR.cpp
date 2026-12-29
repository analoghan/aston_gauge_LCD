#include "TCA9554PWR.h"

static bool exio_write(uint8_t reg, uint8_t data) {
  Wire.beginTransmission(TCA9554_ADDRESS);
  Wire.write(reg);
  Wire.write(data);
  if (Wire.endTransmission() == 0) return true;
  printf("TCA9554: write to register %u failed\r\n", reg);
  return false;
}

void tca9554pwr_init(uint8_t inputs) { exio_write(TCA9554_CONFIG_REG, inputs); }

void set_exio(uint8_t pin, uint8_t level) {
  uint8_t out;
  if (!i2c_read(TCA9554_ADDRESS, TCA9554_OUTPUT_REG, &out, 1)) out = 0xFF;   // The chip's own start-up state
  const uint8_t mask = 1 << (pin - 1);
  exio_write(TCA9554_OUTPUT_REG, level ? out | mask : out & ~mask);
}
