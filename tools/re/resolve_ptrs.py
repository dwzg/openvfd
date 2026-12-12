#!/usr/bin/env python3
"""Replace PTR_DAT_xxxxxxxx / PTR_FUN_xxxxxxxx in Ghidra output with the literal value stored there.

Usage: python3 -I tools/re/resolve_ptrs.py backup/stock.bin re/decomp.c re/decomp.resolved.c
The value is appended as a comment-like suffix: PTR_DAT_40223628{=0x60000000}
"""
import re
import struct
import sys

APP_OFFSET = 0x1000


def load(dump_path):
    dump = open(dump_path, "rb").read()
    regions = [(0x40200000, dump)]
    _, nseg = dump[APP_OFFSET], dump[APP_OFFSET + 1]
    p = APP_OFFSET + 8
    for _ in range(nseg):
        addr, ln = struct.unpack_from("<II", dump, p)
        if not 0x40200000 <= addr < 0x40300000:
            regions.append((addr, dump[p + 8:p + 8 + ln]))
        p += 8 + ln
    return regions


def read32(regions, addr):
    for base, data in regions:
        if base <= addr and addr + 4 <= base + len(data):
            return struct.unpack_from("<I", data, addr - base)[0]
    return None


def main(dump_path, src, dst):
    regions = load(dump_path)
    pat = re.compile(r"\bPTR_(?:DAT|FUN|LAB|s_\w*?)_([0-9a-f]{8})\b")

    def sub(m):
        v = read32(regions, int(m.group(1), 16))
        return m.group(0) if v is None else f"{m.group(0)}{{={v:#010x}}}"

    with open(src) as f, open(dst, "w") as out:
        for line in f:
            out.write(pat.sub(sub, line))


if __name__ == "__main__":
    main(*sys.argv[1:4])
