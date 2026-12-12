// Bit-banged I2C master on PIN_SCL/PIN_SDA, ~100 kHz, open drain emulated by switching the
// output driver (latch low, enable = pull low, disable = release to the pull-up).
#pragma once
#include "c_types.h"
#include <stdint.h>

void i2c_init(void);   // configures the pins and frees a stuck bus (9 clocks + stop)
bool i2c_write_reg(uint8_t addr, uint8_t reg, const uint8_t *data, uint8_t len);
bool i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *data, uint8_t len);
