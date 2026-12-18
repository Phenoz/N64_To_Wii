#!/usr/bin/env python3
"""The Wii's screenshots against Dolphin's for the same tests and build.

    wii-vs-dolphin.py <out dir> <game> [game ...]

Per test, frame by frame: the Wii's (wii/out/<game>-wii/<test>/port) and
Dolphin's (wii/out/<game>/<test>/port), compared at full size: the mean
difference and the share of pixels that differ by more than 48 (sum of R,
G, B). Small numbers everywhere: Dolphin shows what the Wii does. A frame
far apart: either timing (the two runs at different moments: menus a few
frames early, a camera mid-swing) or a real difference; the sheet
<out>/<game>-<test>.png shows those frames, the Wii's left, Dolphin's right,
to tell which. Writes <out>/report.md.
"""
import glob
import os
import re
import sys

import numpy as np
from PIL import Image

out_dir, games = sys.argv[1], sys.argv[2:]
wii = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
LIMIT = 10.0  # mean difference above which a frame goes on the sheet


def frames(d):
    return {int(re.search(r"(\d+)\.png$", f)[1]): f for f in glob.glob(os.path.join(d, "frame-*.png"))}


rows, missing = [], []
for g in games:
    for s in sorted(glob.glob(os.path.join(wii, g, "tests", "*.txt"))):
        t = os.path.basename(s)[:-4]
        want = sorted(int(l.split()[1]) for l in open(s) if l.startswith("shot "))
        W = frames(os.path.join(wii, "out", f"{g}-wii", t, "port"))
        D = frames(os.path.join(wii, "out", g, t, "port"))
        if not W:
            missing.append(f"{g}/{t}: no Wii screenshots")
            continue
        lost = [n for n in want if n not in W]
        per = []
        for n in sorted(set(W) & set(D)):
            a = np.asarray(Image.open(W[n]).convert("RGB"), dtype=np.int32)
            b = np.asarray(Image.open(D[n]).convert("RGB").resize(a.shape[1::-1]), dtype=np.int32)
            d = np.abs(a - b).sum(axis=2)
            per.append((n, d.mean() / 3, (d > 48).mean() * 100))
        if not per:
            missing.append(f"{g}/{t}: no Dolphin screenshots to compare")
            continue
        bad = [p for p in per if p[1] > LIMIT]
        if bad:
            tiles = []
            for n, m, _ in bad[:8]:
                a = Image.open(W[n]).convert("RGB").resize((320, 240))
                b = Image.open(D[n]).convert("RGB").resize((320, 240))
                tiles.append((a, b))
            sheet = Image.new("RGB", (2 * 324, len(tiles) * 244), (255, 0, 0))
            for i, (a, b) in enumerate(tiles):
                sheet.paste(a, (0, i * 244))
                sheet.paste(b, (324, i * 244))
            sheet.save(os.path.join(out_dir, f"{g}-{t}.png"))
        means = sorted(p[1] for p in per)
        worst = max(per, key=lambda p: p[1])
        rows.append((worst[1], g, t, len(W), len(want), lost, means[len(means) // 2], worst, len(bad)))

rows.sort(reverse=True)
with open(os.path.join(out_dir, "report.md"), "w") as f:
    f.write("# The Wii against Dolphin\n\n")
    f.write("Mean colour difference per frame, full size (0 = the same). Over "
            f"{LIMIT:g}: on the test's sheet (`<game>-<test>.png`, the Wii left).\n\n")
    f.write("| test | Wii shots | median | worst (frame, mean, pixels off) | frames over |\n|---|---|---|---|---|\n")
    for worst_m, g, t, got, want, lost, med, worst, nbad in rows:
        shots = f"{got}/{len(want) if isinstance(want, list) else want}"
        if lost:
            shots += f" (missing from {lost[0]})"
        f.write(f"| {g}/{t} | {shots} | {med:.1f} | {worst[0]}, {worst[1]:.1f}, {worst[2]:.0f}% | {nbad} |\n")
    if missing:
        f.write("\n## Not compared\n\n" + "".join(f"- {m}\n" for m in missing))
print(f"{len(rows)} tests compared, {len(missing)} not; {os.path.join(out_dir, 'report.md')}")
