// Clock face: map positions 0..59 to PT6315 grid/segment bits (formula from docs/hardware.md).
#pragma once
#include <Arduino.h>
#include "pt6315.h"

namespace face {

using Frame = uint16_t[PT6315::GRIDS];

enum class Ring : uint8_t { Outer, Inner };

constexpr uint16_t NUMERALS = 1 << 1;   // segment 1 of every grid: always on in stock firmware
constexpr uint16_t FLAG = 1 << 0;       // grid 0 (G1) segment 0: status flag in stock firmware

inline void clear(Frame f) {
    for (uint8_t g = 0; g < PT6315::GRIDS; g++) f[g] = 0;
}

// Light one ring segment at position p (0..59).
inline void setPos(Frame f, int p, Ring ring) {
    // segment per j; inner ring is outer + 7
    static const uint8_t SEG[10] = {2, 8, 7, 6, 5, 4, 8, 7, 6, 3};
    const int q = ((p - 3) % 60 + 60) % 60;
    const int k = q / 10, j = q % 10;
    const int even = 2 * k, odd = 2 * k + 1;
    const int prev = (2 * k + 11) % 12, next = (2 * k + 2) % 12;
    const uint16_t bit = 1u << (SEG[j] + (ring == Ring::Inner ? 7 : 0));

    if (j == 0) {
        f[prev] |= bit;
        f[even] |= bit;
    } else if (j <= 3) {
        f[even] |= bit;
    } else if (j <= 5) {
        f[even] |= bit;
        f[odd] |= bit;
    } else if (j <= 8) {
        f[odd] |= bit;
    } else {
        f[odd] |= bit;
        f[next] |= bit;
    }
}

inline void numerals(Frame f) {
    for (uint8_t g = 0; g < PT6315::GRIDS; g++) f[g] |= NUMERALS;
}

inline int hourPos(int h, int m, int s) {
    return static_cast<int>((h % 12) * 5.0 + m * 5.0 / 60.0 + s * 5.0 / 3600.0 + 0.5) % 60;
}

// Stock look: hour hand short (inner), minute and second hands long (inner + outer).
inline void clock(Frame f, int h, int m, int s, bool seconds) {
    clear(f);
    numerals(f);
    setPos(f, hourPos(h, m, s), Ring::Inner);
    setPos(f, m, Ring::Inner);
    setPos(f, m, Ring::Outer);
    if (seconds) {
        setPos(f, s, Ring::Inner);
        setPos(f, s, Ring::Outer);
    }
}

}  // namespace face
