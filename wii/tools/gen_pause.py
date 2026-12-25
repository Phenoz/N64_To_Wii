#!/usr/bin/env python3
"""Write each game's tests/pause-long.txt: the test named by "pausetest=" in its
game.conf, then START, a pause of 900 frames (15 seconds and more) and START
again. Port only: many games stop their clock while paused, which the freeze
detector once took for a stopped game (Banjo-Kazooie, 2026-12-24);
"stallclock" keeps the script running then.

    wii/tools/gen_pause.py [game ...]
"""
import glob
import os
import sys

wii = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PLAY = {}
for conf in sorted(glob.glob(f"{wii}/*/game.conf")):
    for l in open(conf):
        if l.startswith("pausetest="):
            PLAY[os.path.basename(os.path.dirname(conf))] = l.split("=", 1)[1].strip()
for g in sys.argv[1:] or PLAY:
    lines = [l.rstrip("\n") for l in open(f"{wii}/{g}/tests/{PLAY[g]}.txt")]
    end = max(int(l.split()[1]) for l in lines if l.startswith("shot"))
    keep = [l for l in lines if l and not l.startswith(("shot", "#", "stallclock"))
            and not (len(l.split()) > 1 and l.split()[1].isdigit() and int(l.split()[1]) > end)]
    # "sync ... ms" counts by the game's race clock, which a pause stops
    # (Hot Wheels: the script never got to its shots); frames will do here.
    keep = [l for l in keep if not (l.startswith("sync") and l.split()[-1] == "ms")]
    t = end + 10
    out = [f"# covers: START after the {PLAY[g]} test, paused for 900 frames, then START again: the game must not be taken for stopped",
           "# port-only"] + keep
    out += [f"stallclock 20 {t}", f"press {t} 4 START"]
    out += [f"shot {t + 60}", f"shot {t + 880}", f"press {t + 900} 4 START", f"shot {t + 980}"]
    open(f"{wii}/{g}/tests/pause-long.txt", "w").write("\n".join(out) + "\n")
