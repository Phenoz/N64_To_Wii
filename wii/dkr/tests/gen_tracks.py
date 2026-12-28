#!/usr/bin/env python3
"""Writes tracks-*.txt, hubs.txt and bosses-*.txt: Diddy Kong Racing's levels
entered one after another in Adventure mode, by the game's own level teleport
(as adventure-race.txt), driving (A held) between the pictures."""
import os
here = os.path.dirname(os.path.abspath(__file__))
SETS = {
    "tracks-1": {3: "Fossil Canyon", 4: "Pirate Lagoon", 6: "Walrus Cove", 7: "Hot Top Volcano", 8: "Whale Bay"},
    "tracks-2": {9: "Snowball Valley", 10: "Crescent Island", 15: "Spaceport Alpha", 17: "Spacedust Alley", 18: "Greenwood Village"},
    "tracks-3": {20: "Windmill Plains", 28: "Frosty Village", 29: "Jungle Falls", 30: "Treasure Caves", 31: "Haunted Woods"},
    "tracks-4": {32: "Darkmoon Caverns", 33: "Star City", 25: "Smokey Castle", 26: "Darkwater Beach", 27: "Icicle Pyramid"},
    "tracks-5": {16: "Horseshoe Gulch"},
    "hubs": {12: "Dino Domain", 24: "Snowflake Mountain", 14: "Sherbet Island", 2: "Dragon Forest", 35: "Future Fun Land"},
    "bosses-1": {1: "Bluey", 40: "Bubbler", 41: "Smokey", 37: "Wizpig"},
    "bosses-2": {46: "Tricky 2", 52: "Bluey 2", 53: "Bubbler 2", 54: "Smokey 2", 55: "Wizpig 2"},
}
head = "".join(l for l in open(f"{here}/adventure-race.txt") if l.startswith("press") and int(l.split()[1]) < 5400)
for name, levels in SETS.items():
    o = f"# covers: levels entered one after another in Adventure mode: {', '.join(levels.values())} (written by gen_tracks.py)\n{head}"
    f = 5400
    for n, title in levels.items():
        o += f"# {n}: {title}\npokeb {f} gNextMap {n:x}\npokeb {f} gLevelLoadType 4\npokeb {f} gLevelLoadTimer+1 1\n"
        o += "".join(f"press {f + d} 3 A\n" for d in (250, 450, 650)) + f"press {f + 800} 380 A\n"
        o += "".join(f"shot {f + d}\n" for d in (200, 400, 600, 780, 1000, 1180))
        f += 1200
    open(f"{here}/{name}.txt", "w").write(o)
