#!/usr/bin/env python3
"""Name a decomp's anonymous libultra functions by their machine code.

Some decomps (TheGh0stShip's Nagano and Rugrats) call libultra by address
(func_8005A5D0) and give its functions descriptive names of their own, but
the runtime replaces libultra by name (osCreateMesgQueue). This compares
each function of the game's ROM with the named functions of other games'
ROMs (other decomps' symbol tables), with every word an address can change
masked: jal and j targets, and the 16-bit immediates of lui and of loads,
stores and addiu/ori (the halves of %hi/%lo pairs). Branch offsets are
kept. A function whose masked code equals exactly one name's is that name.

Usage:
  libultra_names.py <rom.z64> <vram of ROM 0x1000> <functions.tsv> <reference>... > names.tsv

<functions.tsv>: lines "vram size [label]" (hex), the functions to name.
<reference>: "elf:<path.elf>:<rom.z64>" (a linked N64 ELF: symbols with
sizes, ROM offsets from the program headers) or
"toml:<recomp_function_boundaries.toml>:<rom.z64>" (vram, size, name per
function, ROM offset = vram - section vram + section rom).
Output: "vram name label" per function named; unnamed ones to stderr.
"""
import re
import struct
import subprocess
import sys

# Opcodes whose 16-bit immediate can hold an address half.
IMM_MASKED = {0x0F,  # lui
              0x09, 0x0D,  # addiu, ori
              0x20, 0x21, 0x23, 0x24, 0x25, 0x27,  # lb lh lw lbu lhu lwu
              0x28, 0x29, 0x2B,  # sb sh sw
              0x31, 0x35, 0x39, 0x3D,  # lwc1 ldc1 swc1 sdc1
              0x37, 0x3F}  # ld sd


def masked(code):
    out = []
    for (w,) in struct.iter_unpack(">I", code):
        op = w >> 26
        if op in (0x02, 0x03):  # j, jal
            w &= 0xFC000000
        elif op in IMM_MASKED:
            w &= 0xFFFF0000
        out.append(w)
    return tuple(out)


def elf_functions(elf):
    """(vram, size, name, rom offset) for the ELF's functions."""
    segs = []
    for l in subprocess.run(["readelf", "-l", "-W", elf], capture_output=True, text=True).stdout.splitlines():
        m = re.match(r"\s+LOAD\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+0x[0-9a-f]+\s+0x([0-9a-f]+)", l)
        if m:
            segs.append((int(m[2], 16), int(m[3], 16), int(m[1], 16)))
    # ROM offsets: the decomps' ELFs are laid out like the ROM (file offset
    # = ROM offset is not true for all of them), so take the code's bytes
    # from the ELF itself instead.
    data = open(elf, "rb").read()
    out = []
    for l in subprocess.run(["readelf", "-s", "-W", elf], capture_output=True, text=True).stdout.splitlines():
        p = l.split()
        if len(p) >= 8 and p[3] == "FUNC" and p[6] != "UND":
            v, sz, name = int(p[1], 16), int(p[2]), p[7]
            if sz < 8:
                continue
            for sv, ssz, off in segs:
                if sv <= v < sv + ssz:
                    out.append((v, sz, name, data[off + v - sv: off + v - sv + sz]))
                    break
    return out


def toml_functions(toml, rom):
    data = open(rom, "rb").read()
    out = []
    sec_rom = sec_vram = None
    for l in open(toml):
        m = re.match(r"\s*rom\s*=\s*0x([0-9a-fA-F]+)", l)
        if m:
            sec_rom = int(m[1], 16)
        m = re.match(r"\s*vram\s*=\s*0x([0-9a-fA-F]+)", l)
        if m:
            sec_vram = int(m[1], 16)
        m = re.search(r'name\s*=\s*"([^"]+)",\s*vram\s*=\s*0x([0-9a-fA-F]+),\s*size\s*=\s*0x([0-9a-fA-F]+)', l)
        if m and sec_rom is not None:
            v, sz = int(m[2], 16), int(m[3], 16)
            off = v - sec_vram + sec_rom
            out.append((v, sz, m[1], data[off:off + sz]))
    return out


def main():
    rom_path, base, funcs_path = sys.argv[1], int(sys.argv[2], 16), sys.argv[3]
    rom = open(rom_path, "rb").read()
    # Names by masked code; a code shared by different names is ambiguous.
    by_code = {}
    for ref in sys.argv[4:]:
        kind, path, ref_rom = ref.split(":", 2)
        fns = elf_functions(path) if kind == "elf" else toml_functions(path, ref_rom)
        for v, sz, name, code in fns:
            if name.startswith(("func_", "D_", "entrypoint")) or len(code) != sz:
                continue
            by_code.setdefault(masked(code), set()).add(name)
    named = 0
    total = 0
    for l in open(funcs_path):
        p = l.split()
        if not p or p[0].startswith("#"):
            continue
        v, sz = int(p[0], 16), int(p[1], 16)
        label = p[2] if len(p) > 2 else ""
        total += 1
        code = rom[v - base + 0x1000: v - base + 0x1000 + sz]
        names = by_code.get(masked(code), set())
        if len(names) == 1:
            print(f"{v:08x}\t{next(iter(names))}\t{label}")
            named += 1
        else:
            print(f"{v:08x}\t{'ambiguous: ' + ','.join(sorted(names)) if names else 'no match'}\t{label}", file=sys.stderr)
    print(f"{named} of {total} named", file=sys.stderr)


if __name__ == "__main__":
    main()
