// Gauge preview (sim/): stand-in for TCA9554PWR.h (the names the sketch uses).
#pragma once
#include <stdint.h>
#define TCA9554_ADDRESS    0x20
#define TCA9554_INPUT_REG  0x00
#define Low   0
#define High  1
#define EXIO_PIN1 1
#define EXIO_PIN2 2
#define EXIO_PIN3 3
#define EXIO_PIN4 4
#define EXIO_PIN5 5
#define EXIO_PIN6 6
#define EXIO_PIN7 7
#define EXIO_PIN8 8
void set_exio(uint8_t pin, uint8_t state);
void tca9554pwr_init(uint8_t pinState = 0x00);
