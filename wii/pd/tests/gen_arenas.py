#!/usr/bin/env python3
"""Writes arena-*.txt: Perfect Dark's 16 Combat Simulator arenas, one a script
(the original stops when the stage is changed during a match): Challenge 1 as
in combat-sim-2p/-4p, its arena changed in g_MpSetup; two and four players in
turn."""
import os
here = os.path.dirname(os.path.abspath(__file__))
A = [("Skedar", 0x32), ("Pipes", 0x29), ("Ravine", 0x17), ("G5 Building", 0x20), ("Sewers", 0x42),
     ("Warehouse", 0x3c), ("Grid", 0x47), ("Ruins", 0x41), ("Area 52", 0x3b), ("Base", 0x39),
     ("Fortress", 0x44), ("Villa", 0x45), ("Car Park", 0x3d), ("Temple", 0x25), ("Complex", 0x1f), ("Felicity", 0x43)]
for k, (s, lev) in enumerate(A):
    n = 4 if k % 2 == 0 else 2
    src = open(f"{here}/combat-sim-{n}p.txt").read().split("\n")
    head = [l for l in src if l and not l.startswith(("#", "shot")) and int(l.split()[1]) <= 4600]
    o = f"# covers: the Combat Simulator, {n} players, split screen: {s} (written by gen_arenas.py)\n"
    o += "\n".join(head) + f"\npokeb 4350 g_MpSetup+0x11 {lev:x}\n"
    for p in range(1, n + 1):
        o += f"stick 5150 60 0 80 {p}\nstick 5215 180 {[60, -60, 50, -50][p - 1]} 0 {p}\npress {5400 + 10 * p} 4 Z {p}\n"
    o += "".join(f"shot {f}\n" for f in (4800, 5000, 5120, 5200, 5260, 5320, 5380, 5416, 5500))
    open(f"{here}/arena-{s.lower().replace(' ', '-')}.txt", "w").write(o)
