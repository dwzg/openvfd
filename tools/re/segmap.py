#!/usr/bin/env python3
"""Derive the VFD segment map from a literal port of the stock render function FUN_402053f4.

The port mirrors the Ghidra decompilation statement by statement (variable names kept), so the
map comes from the firmware's logic, not from a reading of it. Probing it with one bit at a time
yields, for each of the 60 positions, which (grid, segment) bits the stock firmware lights.

buf[0..12]: 16-bit words, buf[0..11] = PT6315 grids G1..G12, buf[12] is folded into buf[0].
In the firmware, P (puVar8) points one word before buf, advanced by 2 words per iteration.

Usage: python3 -I tools/re/segmap.py [--json out.json]
"""
import json
import sys

M60 = (1 << 60) - 1


def rotr60_3(v):
    """uVar13/uVar16 = 64-bit value >> 3 with bits 0..2 moved to 57..59 (60-bit rotate right by 3)."""
    lo, hi = v & 0xFFFFFFFF, v >> 32
    new_hi = (hi >> 3) & 0x0FFFFFFF | (lo & 7) << 25
    new_lo = (((hi << 32) | lo) >> 3) & 0xFFFFFFFF
    return new_hi << 32 | new_lo


def render(mask_a, mask_b, flag=0, numerals=True):
    """Port of FUN_402053f4 after the masks are built. mask_a = uVar18, mask_b = uVar17."""
    buf = [0] * 13
    if numerals:                       # FUN_40205138: FUN_40205120(i) for i = 1..12
        for i in range(1, 13):
            buf[i] |= 2
    buf[0] = flag & 1                  # *(ushort *)buf = param_4 & 1  (overwrites, as in firmware)

    a = rotr60_3(mask_a)               # uVar16 (lo) / uVar13 (hi)
    b = rotr60_3(mask_b)               # uVar6 (lo) / uVar14 (hi)

    def P(j, k):                       # puVar8[j], puVar8 = buf - 1 + 2k
        return 2 * k - 1 + j

    for k in range(6):                 # uVar15
        u = a & 0xFFFF                 # uVar10
        w = b & 0xFFFF                 # uVar9
        a >>= 10
        b >>= 10

        v2 = (u & 1) << 2
        if k == 0:
            buf[0] |= v2
            buf[11] |= v2              # puVar4 + 0x16
        else:
            buf[P(0, k)] |= v2
            buf[P(1, k)] |= v2

        v2 = (u >> 4 & 1) << 5
        v3 = (u >> 5 & 1) << 4
        u12 = v3 | v2 | (u >> 1 & 1) << 8 | (u >> 2 & 1) << 7 | buf[P(1, k)] | (u >> 3 & 1) << 6
        u11 = v2 | buf[P(2, k)] | v3 | (u >> 6 & 1) << 8 | (u >> 7 & 1) << 7 | (u >> 8 & 1) << 6
        buf[P(1, k)] = u12
        buf[P(2, k)] = u11

        v2 = (u >> 9 & 1) << 3
        v3 = (w & 1) << 9
        if k == 5:
            buf[0] |= v2
            buf[11] |= v2
            buf[P(0, k)] |= v3
            buf[P(1, k)] |= v3
        else:
            buf[P(3, k)] |= v2
            buf[P(2, k)] = u11 | v2
            if k != 0:
                buf[P(0, k)] |= v3
                buf[P(1, k)] |= v3
            else:
                buf[P(1, k)] = u12 | v3
                buf[P(12, k)] |= v3    # puVar8[0xc] = buf[11] for k == 0

        v3 = (w >> 4 & 1) << 12
        v2 = (w >> 5 & 1) << 11
        u11 = v3 | buf[P(2, k)] | v2 | (w >> 6 & 1) << 15 | (w >> 7 & 1) << 14 | (w >> 8 & 1) << 13
        buf[P(1, k)] = v2 | v3 | (w >> 1 & 1) << 15 | (w >> 2 & 1) << 14 | buf[P(1, k)] | (w >> 3 & 1) << 13
        buf[P(2, k)] = u11

        v2 = (w >> 9 & 1) << 10
        if k == 5:
            buf[0] |= v2
            buf[11] |= v2
        else:
            buf[P(2, k)] = u11 | v2
            buf[P(3, k)] |= v2

    buf[0] |= buf[12]
    return buf[:12]


def bits(buf):
    return [(g, s) for g, word in enumerate(buf) for s in range(16) if word >> s & 1]


def hour_pos(h, m, s):
    """FUN_40204fdc: round((h % 12) * 5 + m * 5 / 60 + s * 5 / 3600) % 60, round half away from 0."""
    x = (h % 12) * 5.0 + m * 5.0 / 60.0 + s * 5.0 / 3600.0
    return int(x + 0.5) % 60


def main():
    outer, inner = {}, {}
    for p in range(60):
        outer[p] = bits(render(1 << p, 0, numerals=False))
        inner[p] = bits(render(0, 1 << p, numerals=False))
    numerals = bits(render(0, 0, numerals=True))
    flag = bits(render(0, 0, flag=1, numerals=False))

    print("pos | outer (mask A: minute/second)  | inner (mask B: hour/minute/second)")
    for p in range(60):
        fmt = lambda l: " ".join(f"G{g + 1}.{s}" for g, s in l)
        print(f"{p:3} | {fmt(outer[p]):30} | {fmt(inner[p])}")
    print("always on (FUN_40205138):", " ".join(f"G{g + 1}.{s}" for g, s in numerals))
    print("flag bit (param_4):", " ".join(f"G{g + 1}.{s}" for g, s in flag))

    used = {b for l in list(outer.values()) + list(inner.values()) for b in l} | set(numerals) | set(flag)
    print(f"distinct (grid, segment) bits used: {len(used)} of 192")
    for g in range(12):
        missing = [s for s in range(16) if (g, s) not in used]
        if missing:
            print(f"  G{g + 1}: unused segments {missing}")

    if "--json" in sys.argv:
        out = sys.argv[sys.argv.index("--json") + 1]
        json.dump({"outer": outer, "inner": inner, "always_on": numerals, "flag": flag},
                  open(out, "w"), indent=1)
        print("written", out)


if __name__ == "__main__":
    main()
