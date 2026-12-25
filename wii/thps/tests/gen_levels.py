#!/usr/bin/env python3
"""Writes level-*.txt: free skate (as freeskate.txt) in each other course, the
current level's number (0x800C0E20, the index in the table at 0x800D5C1C) set
just before Select Course is accepted, and its lock flag (0x10 into its table
entry) cleared: a fresh save has only the Warehouse, School and Skate Park."""
import os
here = os.path.dirname(os.path.abspath(__file__))
NAMES = ["warehouse", "school", "mall", "skate-park", "downtown", "downhill-jam", "burnside", "streets", "roswell"]
body = [l for l in open(f"{here}/freeskate.txt") if not l.startswith(("#", "shot"))]
for n, name in enumerate(NAMES):
    if n == 0:
        continue  # freeskate.txt
    o = f"# covers: free skate in {name.replace('-', ' ').title()} (level {n}; written by gen_levels.py)\n" + "".join(body)
    o += f"poke 3250 800c0e20 {n:x}\npoke 3250 {0x800D5C1C + n * 0x78 + 0x10:x} 0\n" + "stick 5400 300 0 80\npress 5500 30 A\n"
    o += "".join(f"shot {f}\n" for f in (3400, 3700, 4000, 4300, 4500, 4700, 5000, 5300, 5600, 5900))
    open(f"{here}/level-{name}.txt", "w").write(o)
