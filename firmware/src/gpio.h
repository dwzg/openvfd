// Register-level GPIO for pins 0..15.
#pragma once
#include "c_types.h"   // SDK: defines bool; do not mix with <stdbool.h>
#include <stdint.h>
#include "regs.h"

void gpio_output(uint8_t pin, bool level);
void gpio_input(uint8_t pin, bool pullup);

static inline void gpio_set(uint8_t pin) { GPIO_OUT_W1TS = 1u << pin; }
static inline void gpio_clear(uint8_t pin) { GPIO_OUT_W1TC = 1u << pin; }
static inline void gpio_write(uint8_t pin, bool level) {
    if (level) gpio_set(pin); else gpio_clear(pin);
}
static inline bool gpio_read(uint8_t pin) { return (GPIO_IN >> pin) & 1u; }
