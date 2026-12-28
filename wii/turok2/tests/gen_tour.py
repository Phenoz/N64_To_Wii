#!/usr/bin/env python3
"""Writes tour-*.txt: every level of Turok 2 (the hub where the portals are,
the parts of the six worlds, the bosses' arenas, the multiplayer arenas),
entered one after another by the game's own warp request, as save.txt does.
The warp numbers below are the first of each level in the cartridge's table of
warp points (298 points, 108 levels). An arena's wall style and start spot are
drawn at random, so the arenas' pictures cannot be compared one to one."""
import os
here = os.path.dirname(os.path.abspath(__file__))
W = {
    "adia": ("the hub and Port of Adia", [99, 1000, 1001, 1002, 1003, 1004, 1006, 1007, 1008, 1009, 1061, 1098]),
    "river": ("River of Souls", [2000, 2001, 2002, 2003, 2004, 2101, 2102, 2103, 2500, 2501, 2601, 2612, 2614]),
    "marshes": ("Death Marshes", [3000, 3001, 3002, 3003, 3004, 3202, 3287, 3288, 3289, 3498, 3777, 3780, 3782]),
    "lair": ("Lair of the Blind Ones", [4000, 4001, 4002, 4003, 4004, 4101, 4104, 4105, 4109, 4111, 4113, 4128, 4130, 4666]),
    "hive-1": ("Hive of the Mantids", [5000, 5001, 5002, 5003, 5004, 5010, 5011, 5013]),
    "hive-2": ("Hive of the Mantids", [5014, 5021, 5033, 5060, 5073, 5110, 5500, 5813]),
    "ship": ("Primagen's Lightship", [6000, 6001, 6002, 6003, 6004, 6010, 6100, 6200, 6202, 6300, 6302, 6402]),
    "bosses": ("the save and boss levels", [7100, 7200, 7300, 7400, 7500, 7501, 7601, 7602]),
    "arenas-1": ("the multiplayer arenas, alone", list(range(9001, 9011))),
    "arenas-2": ("the multiplayer arenas, alone", list(range(9011, 9014)) + list(range(9015, 9021))),
}
head = []
for l in open(f"{here}/save.txt"):
    p = l.split()
    if l.startswith("#") or p[0] in ("pak", "shot") or (p[0] == "poke" and "Warp" in l):
        continue
    if p[0] == "refclock" or int(p[1]) <= 1780:
        head.append(l)
STEP = 260
for name, (what, ids) in W.items():
    o = f"# covers: {what}: warps " + " ".join(map(str, ids)) + " one after another (written by gen_tour.py)\npak\n" + "".join(head)
    f = 2150
    for w in ids:
        o += (f"# {w}\npoke {f} gScene_m_WarpTime 0\npoke {f} gScene_m_WarpFade 1\npoke {f} gScene_m_WarpID {w:x}\npoke {f} gScene_m_WarpState 1\n"
              f"shot {f + 110}\npress {f + 115} 30 CR\nshot {f + 150}\npress {f + 155} 50 CU\nshot {f + 190}\npress {f + 215} 6 Z\nshot {f + 220}\nshot {f + 250}\n")
        f += STEP
    open(f"{here}/tour-{name}.txt", "w").write(o)

# The worlds' ends: the exit portal warps to n999 once the world's missions are
# done and its totem defended (CPlayer__Warp): the scene there, then the hub.
o = "# covers: the ends of the six worlds: the warps the exit portals make once a world is finished (1999 to 6999), one after another (written by gen_tour.py)\npak\n" + "".join(head)
f = 2150
for w in (1999, 2999, 4999, 5999, 6999, 3999):
    o += (f"# {w}\npoke {f} gScene_m_WarpTime 0\npoke {f} gScene_m_WarpFade 1\npoke {f} gScene_m_WarpID {w:x}\npoke {f} gScene_m_WarpState 1\n"
          + "".join(f"shot {f + d}\n" for d in range(60, 500, 60)))
    f += 520
open(f"{here}/level-ends.txt", "w").write(o)

# The first level by all of its warp points (the cartridge's table has 27 for
# its nine parts, tour-adia uses the first of each), in order from the start to
# the way out: each is a door or gate between two parts. Longer walks: on from
# the door, a turn, on again, firing.
ADIA = [1000, 1813, 1001, 1003, 1098, 1814, 1817, 1432, 1061, 1099, 1815, 1816, 1823, 1006, 1819, 1002, 1005, 1060, 1818,
        1007, 1820, 1008, 1057, 1821, 1009, 1822, 1004, 1010, 1062]
# The other five worlds the same way: every warp point of the cartridge's
# table that is a door, a gate or a start (all but n999, level-ends'), by number.
WALK = {
    "adia": ("the Port of Adia from start to end: every warp point of its parts in order", ADIA),
    "river": ("River of Souls: every one of its warp points, by number",
              [2000, 2001, 2002, 2003, 2004, 2100, 2101, 2102, 2103, 2104, 2200, 2201, 2500, 2501, 2600, 2601, 2602, 2603, 2604, 2605,
               2606, 2607, 2608, 2610, 2611, 2612, 2613, 2614, 2615, 2616, 2617, 2666]),
    "marshes": ("Death Marshes: every one of its warp points, by number",
                [3000, 3001, 3002, 3003, 3004, 3201, 3202, 3287, 3288, 3289, 3290, 3498, 3501, 3502, 3503, 3504, 3505, 3506, 3507,
                 3510, 3511, 3512, 3513, 3514, 3777, 3778, 3779, 3780, 3781, 3782]),
    "lair": ("Lair of the Blind Ones: every one of its warp points, by number",
             [4000, 4001, 4002, 4003, 4004, 4100, 4101, 4104, 4105, 4106, 4107, 4108, 4109, 4110, 4111, 4112, 4113, 4114, 4115, 4116,
              4117, 4118, 4120, 4121, 4124, 4125, 4128, 4129, 4130, 4131, 4132, 4656, 4666]),
    "hive": ("Hive of the Mantids: every one of its warp points, by number",
             [5000, 5001, 5002, 5003, 5004, 5010, 5011, 5013, 5014, 5020, 5021, 5023, 5024, 5033, 5034, 5053, 5054, 5060, 5062, 5070,
              5071, 5072, 5073, 5100, 5110, 5120, 5130, 5200, 5201, 5302, 5304, 5500, 5501, 5560, 5561, 5563, 5813, 5814]),
    "ship": ("Primagen's Lightship: every one of its warp points, by number",
             [6000, 6001, 6002, 6003, 6004, 6010, 6020, 6100, 6101, 6198, 6199, 6200, 6201, 6202, 6203, 6298, 6299, 6300, 6301, 6302,
              6303, 6398, 6399, 6400, 6401, 6402, 6403, 6404, 6405, 6498, 6499, 6788, 6789, 6790]),
}
for name, (what, ids) in WALK.items():
    o = f"# covers: {what}, walking on from each door, turning and firing (written by gen_tour.py)\npak\n" + "".join(head)
    f = 2150
    for w in ids:
        o += (f"# {w}\npoke {f} gScene_m_WarpTime 0\npoke {f} gScene_m_WarpFade 1\npoke {f} gScene_m_WarpID {w:x}\npoke {f} gScene_m_WarpState 1\n"
              f"press {f + 110} 80 CU\nshot {f + 130}\nshot {f + 190}\npress {f + 195} 20 CL\npress {f + 220} 60 CU\npress {f + 230} 6 Z\nshot {f + 235}\nshot {f + 280}\n")
        f += 290
    open(f"{here}/walk-{name}.txt", "w").write(o)
