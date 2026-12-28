#!/usr/bin/env python3
"""Write the tests of the two-player games: graffiti.txt, trick-attack.txt
and horse.txt, each a whole game in the Warehouse to its winner's page and
the menu after it.

Graffiti and Trick Attack: two minutes of flip tricks by both players. Horse
is judged by a turn's best trick (word 0xB5C of the skater, D_800DE7A8), and
no trick scores reliably from a script (README.md), so on both sides player
1's turns are given one; player 2 gets a letter for each it does not match
(D_800DE9D8, a word a player), and from the fourth turn on has four."""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
HEAD = """stick 10 2 0 0 2
press 120 6 A
press 320 6 A
press 1400 6 START
press 1610 6 START
press 1880 6 DD
press 2060 6 A
"""
# Two Players offers the three games; player 2 leaves the pad alone until the
# skaters are chosen (an A from there takes the first game).
GAMES = [
    ("graffiti", 0, 7100, "Graffiti (walls and rails tagged by tricks), two minutes: the tags, Game Over, the winner"),
    ("trick-attack", 1, 7100, "Trick Attack (the higher score), two minutes: the scores, Game Over, the winner"),
    ("horse", 2, 7100, "Horse (a trick to beat in turns, a letter for each miss): the word, the score set (500, 700: poked), the match missed, the first letter and the last (poked to the fourth between), You are a HORSE"),
]
for name, down, end, what in GAMES:
    o = f"# covers: two players: the choice of game, Select Players, Boards and Course, the rules page, then a game of {what}, the menu after it (written by gen_twoplayer.py)\n" + HEAD
    o += "".join(f"press {2180 + 80 * i} 6 DD\n" for i in range(down)) + "press 2360 6 A\npress 2640 6 A\n"
    o += "press 2800 6 A\npress 2820 6 A 2\npress 3000 6 A\npress 3020 6 A 2\npress 3240 6 A\npress 3560 6 A\n"
    if name == "horse":
        # Turns of 520 frames: Continue by either player, eight seconds.
        shots = [2140, 2320, 2500, 3340, 3670]
        o += "press 3890 6 A\n"
        for k in range(4):
            b = 3990 + 520 * k
            o += f"press {b} 6 A\npress {b} 6 A 2\nstick {b + 20} 200 0 60\nstick {b + 20} 200 0 60 2\n"
            if k % 2 == 0:
                o += f"pokep {b + 200} 800de7a8 b5c {500 + 100 * k:x}\n"
            if k == 3:
                o += f"poke {b + 100} 800de9dc 4\n"
            shots += [b + d for d in (-20, 60, 225, 290, 350, 400, 450)]
        o += "press 6070 6 A\npress 6070 6 A 2\n"
        shots += [6050, 6200, 6300]
        o += "".join(f"shot {f}\n" for f in shots)
        open(os.path.join(HERE, name + ".txt"), "w").write(o)
        continue
    o += "stick 3800 60 0 80\nstick 3800 60 0 80 2\n"
    for i, f in enumerate(range(3900, end, 200)):
        for p in ("", " 2"):
            o += f"press {f} 25 A{p}\npress {f + 22} 12 {('DL', 'DR')[i % 2]}{p}\npress {f + 27} 6 CL{p}\n"
        if i % 3 == 2:
            o += f"stick {f + 80} 40 60 60\nstick {f + 80} 40 -60 60 2\n"
    o += f"press {end + 400} 6 A\n"
    shots = [2140, 2320, 2500, 2740, 2920, 3140, 3340, 3520] + list(range(3700, end + 300, 200)) + [end + 350, end + 460, end + 560]
    o += "".join(f"shot {f}\n" for f in shots)
    open(os.path.join(HERE, name + ".txt"), "w").write(o)
