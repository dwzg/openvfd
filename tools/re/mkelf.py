#!/usr/bin/env python3
"""Wrap an ESP8266 flash dump into an ELF file that Ghidra can load with the right memory map.

Usage: python3 -I tools/re/mkelf.py backup/stock.bin re/eagle.rom.addr.v6.ld re/stock.elf

Layout:
  .flash   whole flash, memory-mapped at 0x40200000 (irom0 code + PROGMEM data)
  .iramN   IRAM segments of the app image at flash 0x1000
  .dramN   initialised DRAM segments of that image
  .bss     rest of DRAM, uninitialised
  .rom     mask ROM at 0x40000000, uninitialised, symbols only
  .periph  peripheral registers at 0x60000000, uninitialised
"""
import re
import struct
import sys

APP_OFFSET = 0x1000
FLASH_BASE = 0x40200000
DRAM_END = 0x40000000

SHT_PROGBITS, SHT_SYMTAB, SHT_STRTAB, SHT_NOBITS = 1, 2, 3, 8
SHF_WRITE, SHF_ALLOC, SHF_EXEC = 1, 2, 4
EM_XTENSA = 94


def parse_app(dump):
    magic, nseg, _mode, _size, entry = struct.unpack_from("<BBBBI", dump, APP_OFFSET)
    assert magic == 0xE9, f"no app image at {APP_OFFSET:#x}"
    segs, p = [], APP_OFFSET + 8
    for _ in range(nseg):
        addr, ln = struct.unpack_from("<II", dump, p)
        segs.append((addr, dump[p + 8:p + 8 + ln]))
        p += 8 + ln
    return entry, segs


def rom_symbols(path):
    syms = []
    for m in re.finditer(r"PROVIDE\s*\(\s*(\w+)\s*=\s*(0x[0-9a-fA-F]+)\s*\)", open(path).read()):
        syms.append((m.group(1), int(m.group(2), 16)))
    return syms


def main(dump_path, rom_ld, out_path):
    dump = open(dump_path, "rb").read()
    entry, segs = parse_app(dump)

    sections = [(".flash", SHT_PROGBITS, SHF_ALLOC | SHF_EXEC, FLASH_BASE, dump)]
    dram_top = 0
    n_iram = n_dram = 0
    for addr, data in segs:
        if 0x40100000 <= addr < 0x40108000:
            sections.append((f".iram{n_iram}", SHT_PROGBITS, SHF_ALLOC | SHF_EXEC, addr, data))
            n_iram += 1
        elif 0x3FFE8000 <= addr < DRAM_END:
            sections.append((f".dram{n_dram}", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE, addr, data))
            n_dram += 1
            dram_top = max(dram_top, addr + len(data))
        # the irom0 segment is already covered by .flash
    bss_start = (dram_top + 15) & ~15
    sections.append((".bss", SHT_NOBITS, SHF_ALLOC | SHF_WRITE, bss_start, DRAM_END - bss_start))
    sections.append((".rom", SHT_NOBITS, SHF_ALLOC | SHF_EXEC, 0x40000000, 0x10000))
    sections.append((".periph", SHT_NOBITS, SHF_ALLOC | SHF_WRITE, 0x60000000, 0x2000))

    # string tables
    shstr = bytearray(b"\0")
    def add(tab, s):
        off = len(tab); tab += s.encode() + b"\0"; return off
    names = [add(shstr, s[0]) for s in sections]
    n_symtab, n_strtab, n_shstr = add(shstr, ".symtab"), add(shstr, ".strtab"), add(shstr, ".shstrtab")

    strtab = bytearray(b"\0")
    symtab = bytearray(16)  # null symbol
    for name, addr in rom_symbols(rom_ld):
        shndx = next((i + 1 for i, s in enumerate(sections)
                      if s[3] <= addr < s[3] + (s[4] if isinstance(s[4], int) else len(s[4]))), 0xFFF1)
        stype = 2 if 0x40000000 <= addr < 0x40010000 else 1  # FUNC in ROM, else OBJECT
        symtab += struct.pack("<IIIBBH", add(strtab, name), addr, 0, (1 << 4) | stype, 0, shndx)

    # file layout: ehdr | phdrs | section data | symtab | strtab | shstrtab | shdrs
    alloc = sections
    phoff = 52
    data_off = phoff + 32 * len(alloc)
    blobs, offsets, cur = [], [], data_off
    for _, typ, _, _, data in alloc:
        offsets.append(cur)
        if typ != SHT_NOBITS:
            blobs.append(bytes(data)); cur += len(data)
    sym_off = cur; cur += len(symtab)
    str_off = cur; cur += len(strtab)
    shs_off = cur; cur += len(shstr)
    shoff = (cur + 3) & ~3

    out = bytearray()
    ident = b"\x7fELF" + bytes([1, 1, 1]) + bytes(9)
    out += ident + struct.pack("<HHIIIIIHHHHHH", 2, EM_XTENSA, 1, entry, phoff, shoff, 0,
                               52, 32, len(alloc), 40, len(alloc) + 4, len(alloc) + 3)
    for (_, typ, flags, addr, data), off in zip(alloc, offsets):
        filesz = 0 if typ == SHT_NOBITS else len(data)
        memsz = data if typ == SHT_NOBITS else len(data)
        pflags = 4 | (2 if flags & SHF_WRITE else 0) | (1 if flags & SHF_EXEC else 0)
        out += struct.pack("<IIIIIIII", 1, off, addr, addr, filesz, memsz, pflags, 4)
    for b in blobs:
        out += b
    out += symtab + strtab + shstr
    out += bytes(shoff - len(out))

    out += bytes(40)  # null section
    for (name, typ, flags, addr, data), nm, off in zip(alloc, names, offsets):
        size = data if typ == SHT_NOBITS else len(data)
        out += struct.pack("<IIIIIIIIII", nm, typ, flags, addr, off, size, 0, 0, 4, 0)
    strtab_idx = len(alloc) + 2
    out += struct.pack("<IIIIIIIIII", n_symtab, SHT_SYMTAB, 0, 0, sym_off, len(symtab), strtab_idx, 1, 4, 16)
    out += struct.pack("<IIIIIIIIII", n_strtab, SHT_STRTAB, 0, 0, str_off, len(strtab), 0, 0, 1, 0)
    out += struct.pack("<IIIIIIIIII", n_shstr, SHT_STRTAB, 0, 0, shs_off, len(shstr), 0, 0, 1, 0)

    open(out_path, "wb").write(out)
    for (name, typ, _, addr, data) in alloc:
        size = data if typ == SHT_NOBITS else len(data)
        print(f"{name:8} {addr:#010x} {size:#9x}")
    print(f"entry {entry:#x}, {len(symtab) // 16 - 1} ROM symbols -> {out_path}")


if __name__ == "__main__":
    main(*sys.argv[1:4])
