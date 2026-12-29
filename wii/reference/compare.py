#!/usr/bin/env python3
"""Compare the port's screenshots with the original's, frame by frame.

Usage: compare.py <port-shots-dir> <reference-shots-dir> <out.png> [columns]

For every frame present in both (frame-N.png / ref-N.png) the sheet shows the
original on the left and the port on the right. Each pair gets a difference
score: mean absolute colour difference after shrinking both to 80x60, which
ignores filtering and sub-pixel differences between the two renderers but
catches missing, misplaced or miscoloured things. Pairs are also printed,
worst first.

It also names the first frame, in order, whose score is above the limit
(12, or N64RT_DIFF_LIMIT): where the two runs part ways. first-diff.png, next
to out.png, shows that frame and the last one below the limit: original,
port, and a heat map of the difference with the most different area boxed.
Look at that image first; it is usually all that is needed.
"""
import glob, os, re, sys
import numpy as np
from PIL import Image, ImageDraw

port_dir, ref_dir, out = sys.argv[1], sys.argv[2], sys.argv[3]
cols = int(sys.argv[4]) if len(sys.argv) > 4 else 3

def frames(d, prefix):
    r = {}
    for f in glob.glob(os.path.join(d, prefix + "*.png")):
        m = re.search(r"(\d+)\.png$", f)
        if m: r[int(m[1])] = f
    return r

port, ref = frames(port_dir, "frame-"), frames(ref_dir, "ref-")
common = sorted(set(port) & set(ref))
if not common:
    sys.exit("no frames in common")

W, H = 320, 240
# game.conf ref_crop=x0,y0,x1,y1: the part of the original's picture the game
# draws in, where the renderer shows the black margins a TV hides (angrylion).
crop = [int(v) for v in os.environ.get("N64RT_REF_CROP", "").split(",") if v]
def ref_open(f):
    im = Image.open(f).convert("RGB")
    return (im.crop(crop) if crop else im).resize((W, H), Image.BILINEAR)
rows = (len(common) + cols - 1) // cols
sheet = Image.new("RGB", (cols * (2 * W + 8), rows * (H + 4)), (40, 40, 40))
scores = []
for i, n in enumerate(common):
    a = ref_open(ref[n])
    b = Image.open(port[n]).convert("RGB").resize((W, H), Image.BILINEAR)
    sa = np.asarray(a.resize((80, 60), Image.BOX), dtype=np.float32)
    sb = np.asarray(b.resize((80, 60), Image.BOX), dtype=np.float32)
    score = float(np.abs(sa - sb).mean())
    scores.append((score, n))
    x, y = (i % cols) * (2 * W + 8), (i // cols) * (H + 4)
    sheet.paste(a, (x, y)); sheet.paste(b, (x + W, y))
    d = ImageDraw.Draw(sheet)
    d.text((x + 4, y + 2), f"{n} original", fill=(255, 255, 0))
    d.text((x + W + 4, y + 2), f"port  diff {score:.1f}", fill=(255, 255, 0) if score < 12 else (255, 80, 80))
sheet.save(out)
for score, n in sorted(scores, reverse=True):
    print(f"frame {n:6d}  diff {score:5.1f}")
print(f"{len(common)} pairs -> {out}")

limit = float(os.environ.get("N64RT_DIFF_LIMIT", "12"))
by_frame = dict((n, sc) for sc, n in scores)
first = next((n for n in common if by_frame[n] > limit), None)
if first is None:
    print(f"first divergence: none (all frames at or below {limit:g})")
else:
    before = [n for n in common if n < first and by_frame[n] <= limit]
    prev = before[-1] if before else None
    rows_ = [n for n in (prev, first) if n is not None]
    fd = Image.new("RGB", (3 * W + 8, len(rows_) * (H + 4)), (40, 40, 40))
    d = ImageDraw.Draw(fd)
    for r, n in enumerate(rows_):
        a = ref_open(ref[n])
        b = Image.open(port[n]).convert("RGB").resize((W, H), Image.BILINEAR)
        diff = np.abs(np.asarray(a, dtype=np.float32) - np.asarray(b, dtype=np.float32)).mean(axis=2)
        heat = Image.fromarray(np.clip(diff * 4, 0, 255).astype(np.uint8)).convert("RGB")
        y = r * (H + 4)
        fd.paste(a, (0, y)); fd.paste(b, (W + 4, y)); fd.paste(heat, (2 * W + 8, y))
        # box the 40x40 block with the largest difference
        cells = diff[: H // 40 * 40, : W // 40 * 40].reshape(H // 40, 40, W // 40, 40).mean(axis=(1, 3))
        cy, cx = np.unravel_index(int(cells.argmax()), cells.shape)
        for x0 in (0, W + 4, 2 * W + 8):
            d.rectangle((x0 + cx * 40, y + cy * 40, x0 + cx * 40 + 39, y + cy * 40 + 39), outline=(255, 0, 0))
        d.text((4, y + 2), f"{n} original", fill=(255, 255, 0))
        d.text((W + 8, y + 2), f"port  diff {by_frame[n]:.1f}", fill=(255, 255, 0))
        d.text((2 * W + 12, y + 2), "difference", fill=(255, 255, 0))
    fpath = os.path.join(os.path.dirname(os.path.abspath(out)), "first-diff.png")
    fd.save(fpath)
    print(f"first divergence: frame {first} (diff {by_frame[first]:.1f})"
          + (f", last match frame {prev}" if prev is not None else ", no matching frame before it") + f" -> {fpath}")
