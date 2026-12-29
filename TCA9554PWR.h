// The TCA9554 I/O expander on the original board: display reset and select, and the buttons (GaugeBoard.cpp).
#pragma once
#include "I2C_Driver.h"

#define TCA9554_ADDRESS     0x20
#define TCA9554_INPUT_REG   0x00
#define TCA9554_OUTPUT_REG  0x01
#define TCA9554_CONFIG_REG  0x03

#define Low   0
#define High  1
#define EXIO_PIN1   1   // display reset
#define EXIO_PIN3   3   // display select
#define EXIO_PIN4   4

void tca9554pwr_init(uint8_t inputs);           // One bit per pin (bit 0 = P1): 1 = input, 0 = output
void set_exio(uint8_t pin, uint8_t level);      // Pin 1-8, Low or High; the other pins keep theirs
