#!/usr/bin/env python3
"""Rewrite uses of the game's TLB-mapped variables (tlb_vars.txt) in
preprocessed C, on its way to the compiler.

On the N64 these variables exist only at 0x08xxxxxx, through the TLB: the
scenario file's variables (scFileVar*, in whichever file is mapped) and the
TLB overlays' bss. The Wii has no such mapping, so each use becomes an
access through gga_tlb() (gga_stubs.c), which translates the address with
the page mappings the game made (osMapTLB). Declarations are left alone:
__typeof__ keeps each variable's type. A use that casts the address to an
integer gets the N64 address itself.

Usage: tlb_vars.py <tlb_vars.txt>   (stdin to stdout)
"""
import re
import sys

addrs = {}
for line in open(sys.argv[1]):
    p = line.split()
    if len(p) == 2:
        addrs[p[0]] = p[1]
if not addrs:
    sys.stdout.write(sys.stdin.read())
    sys.exit(0)
alt = "|".join(map(re.escape, sorted(addrs, key=len, reverse=True)))
name = re.compile(r"\b(" + alt + r")\b")
# The address itself, cast to an integer: the N64 address (scenario.c takes
# (u32) scFileVarPlayer and keeps its low 24 bits as an offset in the file).
cast = re.compile(r"\(\s*(u32|s32|uintptr_t|int|unsigned int)\s*\)\s*&?\s*(" + alt + r")\b")
decl = re.compile(r"^\s*extern\b")
out = []
for line in sys.stdin:
    if decl.match(line) or not name.search(line):
        out.append(line)
        continue
    line = cast.sub(lambda m: f"({m.group(1)}) {addrs[m.group(2)]}u", line)
    out.append(name.sub(lambda m: f"(*(__typeof__({m.group(1)}) *)gga_tlb({addrs[m.group(1)]}u))", line))
sys.stdout.write("void *gga_tlb(unsigned int addr);\n")
sys.stdout.writelines(out)
