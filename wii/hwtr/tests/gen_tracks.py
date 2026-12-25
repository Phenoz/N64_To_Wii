#!/usr/bin/env python3
"""Writes track-*.txt: the race of race.txt on each other track, chosen in the
player's profile (Profile.track, and trackUnlocks) before the last A of the
menus. gTrackNames has eight: the slots left out here are empty, and the
game crashes on them on both sides."""
import os
here = os.path.dirname(os.path.abspath(__file__))
race = open(f"{here}/race.txt").read().split("\n")
body = [l for l in race[1:] if l and not l.startswith("shot 1600")]
at = next(k for k, l in enumerate(body) if l.startswith("press 1700"))
for n in (0, 1, 2, 3, 4, 5, 7, 8):
    p = [f"pokep 1660 gProfileP1 1c fff", f"pokep 1660 gProfileP1 20 1d{n:02x}0000"]
    o = [f"# covers: race.txt on track {n % 3 + 1} of cup {n // 3 + 1} (written by gen_tracks.py)"] + body[:at] + p + body[at:]
    open(f"{here}/track-{n + 1:02d}.txt", "w").write("\n".join(o) + "\n")
