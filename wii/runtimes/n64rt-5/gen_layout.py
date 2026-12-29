#!/usr/bin/env python3
"""Place the game's global variables at their original N64 addresses.

Decompiled code often relies on which variable follows which in memory (an
"array of 1" whose second element is the next variable, a table split over two
names, a loop that runs one past the end). On the N64 that works because the
linker laid the variables out in a known order; any other layout breaks it.
N64 RAM (0x80000000-0x80400000) is ordinary free memory on the Wii and the
program itself is linked above it, so the simplest faithful answer is to give
every variable the address it had on the N64.

The game is compiled with -fdata-sections (one section per variable). This
script matches those sections to N64 symbols by name and writes:

  <out.ld>  a complete Wii linker script (devkitPPC's, with the N64 ranges
            added) that puts each matched section at its N64 address;
  <out.c>   the ranges for the runtime to clear at start-up: all of the N64
            RAM below the program except the loaded ranges.

Usage: gen_layout.py <n64 `readelf -s -W` output> <out.ld> <out.c> <lo-hi>[,<lo-hi>...]
                     <link base> <rvl.ld> <libogc_common.ld> <object>...
  lo-hi: N64 address ranges (hex) whose layout is unique. Code overlays that
  share an address range cannot all live there at once; leave them out and
  their variables get ordinary Wii addresses.
Needs powerpc-eabi-readelf.
"""
import collections
import re
import subprocess
import sys

nm_path, out_ld, out_c, ranges_arg, link_base, rvl_ld, common_ld = sys.argv[1:8]
objects = sys.argv[8:]
ranges = [tuple(int(x, 16) for x in r.split("-")) for r in ranges_arg.split(",")]

# N64 data symbols from `readelf -s -W`: name -> {(address, size)}.
n64 = collections.defaultdict(set)
all_addrs = set()
for line in open(nm_path):
    p = line.split()
    # Num: Value Size Type Bind Vis Ndx Name
    if len(p) == 8 and p[0].endswith(":") and p[0] != "Num:" and p[3] in ("OBJECT", "NOTYPE") and p[6] not in ("ABS", "UND"):
        a = int(p[1], 16)
        all_addrs.add(a)
        if p[3] == "OBJECT":
            n64[p[7]].add((a, int(p[2], 0)))
sorted_addrs = sorted(all_addrs)
import bisect

def room(addr, size):
    """Bytes available at an N64 address: up to the next symbol, or the
    symbol's own size if that is larger (a name inside it). The stated size
    alone is not enough: decomps that assemble their data take sizes from
    hand-written annotations, which can be short (Snowboard Kids)."""
    i = bisect.bisect_right(sorted_addrs, addr)
    gap = (sorted_addrs[i] - addr) if i < len(sorted_addrs) else (size or 1 << 30)
    return max(size, gap)

def in_ranges(a):
    return any(lo <= a < hi for lo, hi in ranges)

# Wii sections named after a variable.
SEC = re.compile(r"^\s*\[\s*\d+\]\s+(\.(data|bss|rodata|sdata|sbss|sdata2|sbss2)(?:\.rel(?:\.ro)?(?:\.local)?)?\.([A-Za-z_][A-Za-z0-9_]*))\s+(\w+)\s+\w+\s+\w+\s+([0-9a-f]+)")
candidates = collections.defaultdict(list)  # symbol -> [(object, section, size, is_bss)]
for obj in objects:
    out = subprocess.run(["powerpc-eabi-readelf", "-S", "-W", obj], check=True, capture_output=True, text=True).stdout
    for line in out.splitlines():
        m = SEC.match(line)
        if m:
            candidates[m[3]].append((obj, m[1], int(m[5], 16), m[4] == "NOBITS"))

placed, skipped_dup, skipped_range, too_big = [], 0, 0, []
for sym, secs in candidates.items():
    if sym not in n64:
        continue
    if len(secs) != 1 or len(n64[sym]) != 1:
        skipped_dup += 1
        continue
    addr, n64_size = next(iter(n64[sym]))
    if not in_ranges(addr):
        skipped_range += 1
        continue
    obj, sec, size, is_bss = secs[0]
    if size == 0:
        continue
    if size > room(addr, n64_size):
        too_big.append((sym, size, room(addr, n64_size)))
        continue
    placed.append((addr, size, is_bss, obj, sec, sym))

placed.sort()
# Overlap check (two Wii variables claiming the same N64 bytes).
clean, end = [], 0
for item in placed:
    if item[0] < end:
        too_big.append((item[5], item[1], 0))
        continue
    clean.append(item)
    end = item[0] + item[1]
placed = clean

# One output section per fixed range. A range holding any initialised data
# becomes a loaded section (zero data inside it is simply stored as zeros); a
# range of only zero data is NOLOAD and cleared by the runtime at start-up.
groups = []
for lo, hi in ranges:
    items = [it for it in placed if lo <= it[0] < hi]
    if items:
        groups.append((all(it[2] for it in items), items))

# The complete Wii linker script (devkitPPC's rvl.ld with libogc_common.ld
# folded in) plus the N64 ranges, each with a program header of its own. It
# has to be the whole script: variable sections must be claimed here before
# the stock ".data.*" / ".bss.*" patterns see them. The build makes it replace
# rvl.ld through a specs file.
rvl = open(rvl_ld).read()
common = open(common_ld).read()
common_sections = common[common.index("SECTIONS {") + len("SECTIONS {"):common.rindex("}")]
tail = rvl[rvl.index("PROVIDE_HIDDEN"):].replace("INCLUDE libogc_common.ld", "")
with open(out_ld, "w") as f:
    f.write("/* Generated by gen_layout.py from rvl.ld + libogc_common.ld - do not edit. */\n")
    f.write(common[:common.index("PHDRS")])  # output format, entry point, fixed symbols
    f.write("PHDRS {\n\tstub PT_LOAD FLAGS(5);\n")
    for i, (is_bss, _) in enumerate(groups):
        if not is_bss:
            f.write(f"\tn64_{i} PT_LOAD FLAGS(6);\n")
    f.write("\ttext PT_LOAD FLAGS(5);\n\tdata PT_LOAD FLAGS(6);\n\tbss  PT_LOAD;\n}\n\nSECTIONS {\n")
    f.write("\t. = 0x00003400;\n\t.stub : {\n\t\tKEEP(*(.stub))\n\t} :stub = 0\n\n")
    for i, (is_bss, items) in enumerate(groups):
        start = items[0][0]
        f.write(f"\t.n64_{i} 0x{start:08x} {'(NOLOAD) ' if is_bss else ''}: SUBALIGN(1) {{\n")
        for addr, size, _, obj, sec, sym in items:
            f.write(f"\t\t. = 0x{addr - start:x}; KEEP({obj}({sec}))\n")
        f.write(f"\t}} :{'NONE' if is_bss else f'n64_{i}'}{'' if is_bss else ' = 0'}\n\n")
    f.write(f"\t. = {link_base};\n")
    f.write(common_sections)
    f.write("}\n\n" + tail)

with open(out_c, "w") as f:
    f.write("/* Generated by gen_layout.py - do not edit. Zero-data ranges to clear at start-up. */\n")
    # All of the N64 RAM below the program except the loaded ranges: the
    # zero data placed here, and also the variables the decomp only names by
    # address (symbol_addresses / PROVIDE, no C definition), the heap and the
    # frame buffers. Dolphin starts with RAM zeroed, a real Wii with what the
    # launcher left there (a game waited for ever for a controller
    # read its uncleared gContReadPending said was under way). 0x80004000 is
    # where ordinary Wii programs start; below it are the system's globals.
    loaded = sorted((items[0][0], items[-1][0] + items[-1][1]) for is_bss, items in groups if not is_bss)
    lo, ram_end = 0x80004000, int(link_base, 16)
    f.write("const unsigned int n64rt_bss_runs[][2] = {\n")
    for a, b in loaded + [(ram_end, ram_end)]:
        assert a >= lo, f"loaded range at 0x{a:08x} below 0x{lo:08x}"
        if a > lo:
            f.write(f"    {{ 0x{lo:08x}, 0x{a:08x} }},\n")
        lo = max(lo, b)
    f.write("    { 0, 0 }\n};\n")
runs = groups

print(f"layout: {len(placed)} variables at their N64 addresses in {len(runs)} ranges; "
      f"{skipped_dup} skipped (name not unique), {skipped_range} outside the fixed ranges")
if too_big:
    print(f"layout: {len(too_big)} do not fit their N64 slot and keep Wii addresses: "
          + ", ".join(f"{s}({w}>{r})" for s, w, r in too_big[:12]))
