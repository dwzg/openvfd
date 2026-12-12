// Bit-banged PT6315 VFD controller in 12 grid x 16 segment mode.
#pragma once
#include "c_types.h"   // SDK: defines bool; do not mix with <stdbool.h>
#include <stdint.h>

#define PT6315_GRIDS 12

void pt6315_init(uint8_t brightness);
void pt6315_display(bool on, uint8_t brightness);   // brightness 0..7
void pt6315_write(const uint16_t grids[PT6315_GRIDS]);
