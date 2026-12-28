#!/usr/bin/env python3
"""The 60 fps setting's in-between pictures, judged (N64RT_FPS60=1 run-tests.sh).

  fps60check.py <port folder> <sheet.png> [test script]

A screenshot at frame F is four pictures (settings line fps=60-check,
wii/n64rt/gfx_gx.c): F the in-between picture, F + 1 the game's frame before
it, F + 2 the one after it, F + 3 that one drawn again from the recording.

"again": pixels where F + 3 differs from F + 2. The recording holds everything
the frame drew, so any number above a few is a fault: something drawn that is
not recorded, or that depends on what was drawn since.
"stray": pixels of F that neither neighbour has nearby (each colour outside
the range the two frames have within 4 pixels). Something torn, stretched or
in a third place. Small things that move fast count too, so look at the sheet:
for the worst frames, before / in-between / after / the stray pixels.
Screenshots closer than four frames overlap and are left out: use a test whose
shots are further apart.
"""
import glob
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

NEAR = 9     # box of neighbours, pixels
SLACK = 28   # colour steps outside the range that still pass


def load(folder, n):
    return Image.open(os.path.join(folder, f"frame-{n:05d}.png")).convert("RGB")


def main():
    folder, sheet = sys.argv[1:3]
    have = {int(os.path.basename(p)[6:-4]) for p in glob.glob(folder + "/frame-*.png")}
    rows, alone = [], []
    if len(sys.argv) > 3:
        shots = sorted({int(l.split()[1]) for l in open(sys.argv[3]) if l.startswith("shot ")})
        close = [f for i, f in enumerate(shots)
                 if (i and f - shots[i - 1] < 4) or (i + 1 < len(shots) and shots[i + 1] - f < 4)]
        if close:
            print(f"{len(close)} screenshots left out: less than 4 frames from another")
            have -= {f + i for f in close for i in range(4)}
    start = -4
    for f in sorted(have):
        if f < start + 4:
            continue
        if {f + 1, f + 2, f + 3} <= have:
            start = f
            mid, before, after, again = (load(folder, f + i) for i in range(4))
            m, a, r = (np.asarray(x).astype(int) for x in (mid, after, again))
            lo = np.minimum(*(np.asarray(x.filter(ImageFilter.MinFilter(NEAR))).astype(int) for x in (before, after)))
            hi = np.maximum(*(np.asarray(x.filter(ImageFilter.MaxFilter(NEAR))).astype(int) for x in (before, after)))
            out = ((m < lo - SLACK) | (m > hi + SLACK)).any(axis=2)
            redo = (abs(a - r) > 16).any(axis=2)
            moved = (abs(a - np.asarray(before).astype(int)) > 16).any(axis=2)
            rows.append((int(out.sum()), int(redo.sum()), int(moved.sum()), f, before, mid, after, again, out, redo))
        else:
            alone.append(f)
    for r in rows:
        print(f"frame {r[3]:6d}  stray {r[0]:6d}  again {r[1]:6d}  moved {r[2]:6d}")
    if alone:
        print("no in-between picture:", *alone)
    if rows:
        worst = sorted(rows, key=lambda r: -max(r[0], r[1]))[:5]
        w, h = worst[0][4].size
        im = Image.new("RGB", (len(worst) * (w + 4), 5 * (h + 4)))
        d = ImageDraw.Draw(im)
        for i, r in enumerate(worst):
            pics = list(r[4:8]) + [Image.fromarray((np.dstack([r[8], r[9], r[8] & r[9]]) * 255).astype("uint8"))]
            for j, p in enumerate((pics[0], pics[1], pics[2], pics[3], pics[4])):
                im.paste(p, (i * (w + 4), j * (h + 4)))
            d.text((i * (w + 4) + 3, 2), f"{r[3]} stray {r[0]} again {r[1]}", fill=(255, 255, 0))
        im.save(sheet)
    n = len(rows)
    if n:
        print(f"{n} in-between, {len(alone)} without; stray {sorted(r[0] for r in rows)[n // 2]} / {max(r[0] for r in rows)}, "
              f"again {sorted(r[1] for r in rows)[n // 2]} / {max(r[1] for r in rows)}")
    else:
        print(f"no in-between pictures ({len(alone)} screenshots)")


main()
