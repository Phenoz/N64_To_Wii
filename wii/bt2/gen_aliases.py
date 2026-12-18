#!/usr/bin/env python3
"""Aliases for Global Assault's link: names that the decomp uses for an
address but defines under another name, or not at all.

Writes lines "<name> <target>" (target: a symbol, or a hex address) for
../bt1/gen_syms.py:
  - func_XXXXXXXX -> the first function defined in a source file named
    XXXXXXXX_*.c or XXXXXXXX.c (the decomp names files by address and the
    functions in them descriptively: 8007D884.c defines Steps_InitStep_Leg);
  - any other name the objects leave undefined -> its address from
    config/us/symbol_addrs.txt or a file's "LDSYM name=0x..." comment, or
    the function defined at that address (func_XXXXXXXX or an alias).

Usage: gen_aliases.py <decomp> <undefined.txt> <defined.txt> <object>...
"""
import os
import re
import subprocess
import sys

decomp, undef_path, def_path = sys.argv[1:4]
objects = sys.argv[4:]
undefined = {l.strip() for l in open(undef_path) if l.strip()}
defined = {l.strip() for l in open(def_path) if l.strip()}

aliases = {}
# 1. Address-named files: their first function is the one at that address.
ADDR_FILE = re.compile(r"(?:^|_)(8[0-9A-F]{7})(?:_[^/]*)?\.o$")
for obj in objects:
    m = ADDR_FILE.search(os.path.basename(obj))
    if not m:
        continue
    want = "func_" + m[1]
    if want in defined:
        continue
    # -p: the object's own order (the source's); every function is at 0 in an unlinked
    # object, so -n would order them by name (and by the language setting).
    out = subprocess.run(["powerpc-eabi-nm", "-p", "--defined-only", obj], capture_output=True, text=True).stdout
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and p[1] == "T":
            aliases[want] = p[2]
            break

# 2. Names with an address in the decomp's symbol list or LDSYM comments.
addr_of = {}
is_func = set()
for line in open(os.path.join(decomp, "config/us/symbol_addrs.txt")):
    m = re.match(r"\s*(\w+)\s*=\s*(0x[0-9A-Fa-f]+)\s*;(.*)", line)
    if m:
        addr_of.setdefault(m[1], int(m[2], 16))
        if "type:func" in m[3]:
            is_func.add(m[1])
for root, dirs, files in os.walk(os.path.join(decomp, "src")):
    dirs.sort()  # the first name found for an address wins: same order everywhere
    for f in sorted(files):
        if f.endswith(".c"):
            for m in re.finditer(r"LDSYM (\w+)=(0x[0-9A-Fa-f]+)", open(os.path.join(root, f), errors="replace").read()):
                addr_of.setdefault(m[1], int(m[2], 16))

for name in sorted(undefined - defined):
    if name in aliases or re.fullmatch(r"(D|func)_[0-9A-F]{6,8}", name):
        continue
    # The runtime's own (weak) microcode markers: defining them would tell it
    # the game uses that microcode (gspF3DEX_fifoTextStart means F3DEX 1.x;
    # this game's is F3DEX2, renamed in the Makefile).
    if re.match(r"gsp|rspF3D|n64rt_", name):
        continue
    a = addr_of.get(name)
    if a is None:
        continue
    fname = "func_%08X" % a
    if fname in defined:
        aliases[name] = fname
    elif fname in aliases:
        aliases[name] = aliases[fname]
    elif name in is_func:
        # A function with no Wii definition: the C library or a stub
        # supplies it (memcpy's N64 address would replace the Wii's).
        continue
    else:
        aliases[name] = "0x%08x" % a

for k in sorted(aliases):
    print(k, aliases[k])
sys.stderr.write(f"gen_aliases: {len(aliases)} aliases\n")
