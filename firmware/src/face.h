// Clock face: positions 0..59 (0 = 12 o'clock, clockwise) to PT6315 grid/segment bits.
// Map verified on hardware, see docs/hardware.md.
#pragma once
#include "c_types.h"   // SDK: defines bool; do not mix with <stdbool.h>
#include <stdint.h>
#include "pt6315.h"

typedef uint16_t face_frame[PT6315_GRIDS];

typedef enum { RING_OUTER, RING_INNER } face_ring;

#define FACE_NUMERALS (1u << 1)   // segment 1 of every grid: numerals 1..12
#define FACE_DOT      (1u << 0)   // G1 segment 0: dot between 12 and 1

void face_clear(face_frame f);
void face_numerals(face_frame f);
void face_dot(face_frame f, bool on);
void face_pos(face_frame f, int pos, face_ring ring);
int face_hour_pos(int h, int m, int s);
// Stock look: hour hand short (inner), minute and second hands long (inner + outer).
void face_clock(face_frame f, int h, int m, int s, bool seconds);
