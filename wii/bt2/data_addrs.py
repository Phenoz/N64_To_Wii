#!/usr/bin/env python3
"""N64 addresses of the global variables Global Assault's data units define.

(BattleTanx's version, wii/bt1/data_addrs.py, reads matching_data_units.tsv;
this decomp lists each unit's data instead: config/us/unit_data.tsv and
unit_rodata.tsv, unit name, VRAM and size.)

The decomp has no linked ELF. Each data unit is matched against a byte range
of the ROM (config/us/matching_data_units.tsv: ROM start, size, source,
section). A variable's N64 address is then that range's address plus its
offset in the unit's section. The unit is compiled for the Wii with the
variables kept in source order (-fno-toplevel-reorder) to get the offsets;
the layout rules (big-endian, 32-bit, natural alignment) are the N64's.
Each variable's compiled bytes are checked against the ROM at the address
found, skipping words the Wii object relocates (pointers), so a wrong offset
fails here rather than in the game.

Usage: data_addrs.py <decomp> <rom.z64> <work dir> <cc> <cflags...>
Writes `readelf -s -W`-style lines (for gen_layout.py) to stdout.
"""
import os
import re
import subprocess
import sys

decomp, rom_path, work, cc = sys.argv[1:5]
cflags = sys.argv[5:]
rom = open(rom_path, "rb").read()
ROM_TO_VRAM = 0x80071000 - 0x1000

units = []
for table, sec in (("unit_data.tsv", ".data"), ("unit_rodata.tsv", ".rodata")):
    for line in open(os.path.join(decomp, "config/us", table)):
        if line.startswith("#") or not line.strip():
            continue
        unit, vram, size = line.split("\t")[:3]
        src = None
        for cand in ("src/code/" + unit + ".c", "src/" + unit + ".c"):
            if os.path.exists(os.path.join(decomp, cand)):
                src = cand
                break
        if src is None:
            continue
        units.append((int(vram, 16) - ROM_TO_VRAM, int(size, 16), src, sec))

# The n_audio synthesizer's internals: the runtime replaces them.
SYNTH = {"src/n_audio/" + n + ".c" for n in ("800FFB30_n_drvrnew", "80100050_n_env", "80100A20_n_load",
                                              "80101140_n_resample", "80101320_n_reverb", "80102350_n_synthesizer",
                                              "801028B0_n_save", "80102900_n_mainbus")}
os.makedirs(work, exist_ok=True)
out, bad, n = [], [], 0
by_src = {}
for u in units:
    by_src.setdefault(u[2], []).append(u)
for src, ranges in sorted(by_src.items()):
    # libgcc: the Wii's own replaces it (and its MIPS asm does not build).
    # libultra's OS and the synthesizer's internals: the runtime replaces them.
    if src.startswith("src/libgcc/") or src.startswith("src/libultra/os_") or src in SYNTH:
        continue
    obj = os.path.join(work, src.replace("/", "_") + ".o")
    # As the Makefile does: MIPS register pinning stripped.
    text = re.sub(r'(__asm__|asm) ?\("\$[a-z0-9]+"\)', '', open(os.path.join(decomp, src), errors="replace").read())
    r = subprocess.run([cc, *cflags, "-fno-toplevel-reorder", "-fno-data-sections", "-fno-zero-initialized-in-bss", "-mno-sdata",
                        "-I" + os.path.dirname(os.path.join(decomp, src)), "-x", "c", "-c", "-", "-o", obj],
                       cwd=decomp, input=text, capture_output=True, text=True)
    if r.returncode:
        bad.append(f"{src}: does not compile: {r.stderr.strip().splitlines()[-1] if r.stderr.strip() else '?'}")
        continue
    # Relocated offsets per section, to skip when comparing.
    relocs = {}
    cur = None
    for l in subprocess.run(["powerpc-eabi-readelf", "-r", "-W", obj], capture_output=True, text=True).stdout.splitlines():
        m = re.match(r"Relocation section '\.rela(\S+)'", l)
        if m:
            cur = relocs.setdefault(m[1], set())
            continue
        m = re.match(r"^([0-9a-f]{8})\s", l)
        if m and cur is not None:
            cur.add(int(m[1], 16))
    secbytes = {}
    for sec in {r[3] for r in ranges}:
        b = os.path.join(work, "sec.bin")
        subprocess.run(["powerpc-eabi-objcopy", "-O", "binary", "-j", sec, obj, b], check=True)
        secbytes[sec] = open(b, "rb").read()
    syms = subprocess.run(["powerpc-eabi-nm", "-S", "--defined-only", obj], capture_output=True, text=True).stdout
    secof = {}
    for l in subprocess.run(["powerpc-eabi-objdump", "-t", obj], capture_output=True, text=True).stdout.splitlines():
        p = l.split()
        if len(p) >= 6 and p[1] in ("g", "l") and p[2] == "O":
            secof[p[-1]] = (p[3], p[1] == "g")
    for l in syms.splitlines():
        p = l.split()
        if len(p) != 4:
            continue
        off, size, kind, name = int(p[0], 16), int(p[1], 16), p[2], p[3]
        sec, is_global = secof.get(name, (None, False))
        if not is_global:
            continue
        rs = [r for r in ranges if r[3] == sec]
        if len(rs) != 1:
            bad.append(f"{name} ({src}): section {sec} has {len(rs)} ROM ranges")
            continue
        start, rsize = rs[0][0], rs[0][1]
        data = secbytes[sec]
        # A name that states its address (D_8XXXXXXX) is believed over its
        # offset in the unit (units can hold data outside their own range).
        m = re.fullmatch(r"D_(8[0-9A-F]{7})", name)
        if m and int(m[1], 16) - ROM_TO_VRAM != start + off:
            named = int(m[1], 16) - ROM_TO_VRAM
            chunk = data[off:off + size]
            skip = relocs.get(sec, set())
            if all(off + i in skip or chunk[i:i + 4] == rom[named + i:named + i + 4] for i in range(0, size, 4)):
                n += 1
                out.append(f"{n:6}: {named + ROM_TO_VRAM:08x} {size:5} OBJECT  GLOBAL DEFAULT    1 {name}")
                continue
        ok = off + size <= rsize
        if ok:
            skip = relocs.get(sec, set())
            for i in range(0, size, 4):
                if off + i in skip:
                    continue
                if data[off + i:off + min(i + 4, size)] != rom[start + off + i:start + off + min(i + 4, size)]:
                    ok = False
                    break
        if not ok:
            bad.append(f"{name} ({src}): bytes at 0x{start + off + ROM_TO_VRAM:08x} do not match the ROM")
            continue
        n += 1
        out.append(f"{n:6}: {start + off + ROM_TO_VRAM:08x} {size:5} OBJECT  GLOBAL DEFAULT    1 {name}")

print("\n".join(out))
sys.stderr.write(f"data_addrs: {n} variables placed, {len(bad)} rejected\n")
for b in bad[:30]:
    sys.stderr.write("  " + b + "\n")
# Rejected variables keep Wii addresses: listed for review, not fatal
# (NOTES.md: xprintf.c is not built; gRaceStateUnknownF22C has no users).
sys.exit(0)
