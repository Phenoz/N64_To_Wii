#!/usr/bin/env python3
"""Rewrite IDO-only C in preprocessed Banjo-Kazooie sources for GCC.

A local array initialised from another array (`u8 sp24[3] = D_80368830;`,
which IDO copies) becomes a declaration and a copy of that many bytes.
Reads stdin, writes stdout.
"""
import re
import sys

ARRAY_COPY = re.compile(r"^(\s+)((?:[A-Za-z_]\w*\s+)+\**)([A-Za-z_]\w*)((?:\[[^\]]+\])+)\s*=\s*([A-Za-z_]\w*)\s*;")
for line in sys.stdin:
    m = ARRAY_COPY.match(line)
    if m:
        ind, typ, name, dims, src = m.groups()
        line = f"{ind}{typ}{name}{dims}; __builtin_memcpy({name}, {src}, sizeof({name}));\n"
    sys.stdout.write(line)
