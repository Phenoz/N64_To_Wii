#!/usr/bin/env python3
"""Write the stages-*.txt tests: Goemon's stages one after another, each
entered with the game's own scene change (gGameWork's next task set to Stage,
as stageGoto does) right after the player is chosen; and impact-1..5.txt, the
Impact battles (next task cockpitProc, as stageGotoBattle does).

    wii/gga/tests/gen_stages.py [group ...]

The numbers index the game's stage list (gStageList, 266 entries, in the
decomp's assets/tables/table_0013.c). 30 of them are empty: the original
crashes on one, the port shows black. 0x8C (5ST BOSS-2) is left out: nothing
in the game leads there and the original shows black (its enemy list's count
is wrong, tlb_0252.c), while the port happens to show the fight.
"""
import os
import re
import sys

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(os.path.dirname(os.path.dirname(here)))
r = lambda a, b: list(range(a, b + 1))
GROUPS = {
    "area-1": r(0x14, 0x27),
    "area-2": r(0x28, 0x3A),
    "area-3": r(0x3C, 0x46),
    "area-3-castle": r(0x47, 0x4F) + [0x84, 0x85],
    "area-4": r(0x50, 0x5A),
    "area-4-castle": r(0x5B, 0x63),
    "area-5": r(0x64, 0x6F),
    "area-5-castle": r(0x70, 0x76) + r(0x86, 0x8B) + [0x8D],  # 0x77 (SEKISYO 5): sekisyo-5
    "sekisyo-5": [0x77],
    "rooms": r(0x78, 0x83) + r(0x8F, 0x95),
    "houses-1": r(0x96, 0xAB),
    "houses-2": r(0xB4, 0xC0),
    "houses-3": r(0xC8, 0xD6),
    "houses-5": r(0xD7, 0xE5),
    "houses-4": r(0xE6, 0xF2),
    "houses-6": r(0xF5, 0xFF),
    "staff": r(0x100, 0x109),
}
table = open(f"{root}/gga-decomp/assets/tables/table_0013.c").read()
rows = re.findall(r"\{\s*([^{}]*?)\s*\}", table[table.index("gStageList[266] = {") + 19:])
names = [re.match(r'"([^"]*)"', x).group(1) if x.startswith('"') else None for x in rows]
assert len(names) == 266, len(names)
base = [l.strip() for l in open(f"{here}/newgame.txt")]
base = [l for l in base if l == "pak" or (l.startswith("press") and int(l.split()[1]) < 1950)]
for g in sys.argv[1:] or GROUPS:
    stages = [s for s in GROUPS[g] if names[s]]
    out = [f"# covers: {len(stages)} stages entered one after another, {names[stages[0]]} to {names[stages[-1]]} (written by gen_stages.py)"]
    out += base
    t = 2000
    for s in stages:
        out += [f"# {s:x}: {names[s]}",
                f"pokeb {t} gGameWork+0x1c 0",  # no saved place to start from
                f"pokeb {t} gGameWork+0x11 0", f"pokeb {t} gGameWork+0x12 0",  # no scene running
                f"poke {t} gGameWork+0x98 {s:x}",  # nextArg: the stage
                f"pokeb {t} gGameState+0x22 2",  # skipDraw
                f"poke {t} gGameWork+0x80 00030009",  # flags, nextOverlay
                f"poke {t} gGameWork+0x8c &Stage",  # next
                f"shot {t + 150}", f"stick {t + 155} 60 80 0", f"press {t + 180} 3 A", f"shot {t + 240}"]
        t += 250
    open(f"{here}/stages-{g}.txt", "w").write("\n".join(out) + "\n")
if not sys.argv[1:]:
    for a in range(1, 6):
        t = 2000
        out = [f"# covers: Impact battle {a}: the boss's entrance, the cockpit, moving, punches and the chain pipe (written by gen_stages.py)"]
        out += base
        # The fights sway, blink and spawn by gGameFrameCount (% 5, % 30, sines).
        # The original's is the script's frame; the port's runs 5 ahead (it gets
        # to its first controller read later in the boot): set to the same.
        out += [f"poke 1900 gGameState+0x28 {1900:08x}"]
        out += [f"pokeb {t} gGameState+0x22 2", f"poke {t} gGameWork+0x98 {a}",
                f"poke {t} gGameWork+0x80 0000000a", f"poke {t} gGameWork+0x8c &cockpitProc"]
        # A only: START pauses the battle, and the test clock with it
        out += [f"press {t + 200 + k * 150} 3 A" for k in range(10)]
        for k in range(8):
            out += [f"press {t + 1700 + k * 100} 20 {'B' if k % 2 else 'Z'}",
                    f"stick {t + 1750 + k * 100} 30 {40 if k % 3 else -40} 20"]
        out += [f"shot {f}" for f in range(t + 150, t + 2550, 150)]
        open(f"{here}/impact-{a}.txt", "w").write("\n".join(out) + "\n")
