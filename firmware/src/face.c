#include "face.h"
#include "c_types.h"

void ICACHE_FLASH_ATTR face_clear(face_frame f) {
    for (int g = 0; g < PT6315_GRIDS; g++) f[g] = 0;
}

void ICACHE_FLASH_ATTR face_numerals(face_frame f) {
    for (int g = 0; g < PT6315_GRIDS; g++) f[g] |= FACE_NUMERALS;
}

void ICACHE_FLASH_ATTR face_dot(face_frame f, bool on) {
    if (on) f[0] |= FACE_DOT; else f[0] &= ~FACE_DOT;
}

void ICACHE_FLASH_ATTR face_pos(face_frame f, int pos, face_ring ring) {
    // Each grid holds 5 positions; boundary positions (j = 0, 4, 5, 9) are set in both
    // adjacent grids, because the spike lies partly under each grid's mesh.
    static const uint8_t seg[10] = {2, 8, 7, 6, 5, 4, 8, 7, 6, 3};
    const int q = ((pos - 3) % 60 + 60) % 60;
    const int k = q / 10, j = q % 10;
    const int even = 2 * k, odd = 2 * k + 1;
    const int prev = (2 * k + 11) % 12, next = (2 * k + 2) % 12;
    const uint16_t bit = 1u << (seg[j] + (ring == RING_INNER ? 7 : 0));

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

int ICACHE_FLASH_ATTR face_hour_pos(int h, int m, int s) {
    // Stock: round((h % 12) * 5 + m * 5 / 60 + s * 5 / 3600). Same in integers:
    // seconds since 12 o'clock / 720, rounded half up.
    const int t = (h % 12) * 3600 + m * 60 + s;
    return ((t + 360) / 720) % 60;
}

void ICACHE_FLASH_ATTR face_clock(face_frame f, int h, int m, int s, bool seconds) {
    face_clear(f);
    face_numerals(f);
    face_pos(f, face_hour_pos(h, m, s), RING_INNER);
    face_pos(f, m, RING_INNER);
    face_pos(f, m, RING_OUTER);
    if (seconds) {
        face_pos(f, s, RING_INNER);
        face_pos(f, s, RING_OUTER);
    }
}
