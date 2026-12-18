#!/usr/bin/env python3
"""Rename a unit's static copies of libultra gu functions (guScale's unit
keeps an inline guScaleF; libultra's headers declare guScaleF extern, which
GCC now refuses). Usage: static_gu.py <original.c> <unpinned.c>: the names
come from the original, the renaming is done in the unpinned copy."""
import re
import sys

src = open(sys.argv[1]).read()
names = set(re.findall(r"^static\b[^(;{]*?\b(gu\w+)\s*\(", src, re.M))
if names:
    out = open(sys.argv[2]).read()
    for n in names:
        out = re.sub(r"\b%s\b" % n, n + "_static", out)
    open(sys.argv[2], "w").write(out)
