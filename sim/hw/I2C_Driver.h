// Gauge preview (sim/): stand-in for I2C_Driver.h. Only the TCA9554 expander answers (its P5-P8 buttons come
// from the preview page: sim_set_inputs in sim.cpp).
#pragma once
#include <stdint.h>
bool i2c_scan_address(uint8_t address);
void i2c_init(void);
bool i2c_read(uint8_t driver_addr, uint8_t reg_addr, uint8_t *reg_data, uint32_t length);
bool i2c_write(uint8_t driver_addr, uint8_t reg_addr, const uint8_t *reg_data, uint32_t length);
