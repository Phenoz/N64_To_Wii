#!/usr/bin/env python3
"""Small things that went wrong since the last look: a test's pictures now
against the same test's pictures as they were when last found right.

  spot_check.py check [game[:test] ...]    what matched the original then and
                                           does not now, in several pictures
  spot_check.py save  [game[:test] ...]    today's pictures are right: keep them

A whole picture's score (compare.txt) hardly moves when something small goes
missing: Tony Hawk's skateboard was behind its own shadow from 2026-12-27 to
2026-12-30, in tests that all passed. So this goes by spots of 8 x 8 pixels.
Moving things are a frame apart now and then, which is why a spot counts only
if it is off in picture after picture. Look at the sheet; most of the list is
harmless.

Run `check` after a change to the runtime's drawing, once the tests have run
again, and `save` when what it lists is explained. The kept pictures are in
wii/out/accepted (git-ignored), small; the sheet is wii/out/accepted/spots.png.
"""
import os
import re
import sys
from multiprocessing import Pool

from PIL import Image, ImageChops, ImageDraw

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "out")
KEPT = os.path.join(OUT, "accepted")
W, H = 320, 240
BW, BH = W // 4, H // 4  # spots
MOST = 30  # pictures of a test looked at


def tests(args):
    """(game, test) of every test with pictures, or those asked for."""
    found = []
    for game in sorted(os.listdir(OUT)):
        d = os.path.join(OUT, game)
        # the plain runs only: not -strict, -wii, -240p and so on
        if "-" in game or game in ("accepted", "lane2") or not os.path.isdir(d):
            continue
        for test in sorted(os.listdir(d)):
            if not re.match(r"tmp|zz", test) and frames(os.path.join(d, test, "port"), "frame-"):
                found.append((game, test))
    want = [tuple(a.replace("/", ":").split(":")) for a in args]
    return [k for k in found if not want or (k[0],) in want or k in want]


def frames(d, prefix):
    if not os.path.isdir(d):
        return []
    return sorted(m.group(1) for m in (re.match(prefix + r"(\d+)\.(png|jpg)$", f) for f in os.listdir(d)) if m)


def load(path):
    return Image.open(path).convert("RGB").resize((W, H), Image.BOX)


def spots(a, b):
    return list(ImageChops.difference(a, b).convert("L").resize((BW, BH), Image.BOX).getdata())


def save(k):
    src, dst = os.path.join(OUT, *k, "port"), os.path.join(KEPT, *k)
    os.makedirs(dst, exist_ok=True)
    now = frames(src, "frame-")
    for f in set(frames(dst, "frame-")) - set(now):
        os.remove(os.path.join(dst, f"frame-{f}.jpg"))
    for f in now:
        load(os.path.join(src, f"frame-{f}.png")).save(os.path.join(dst, f"frame-{f}.jpg"), quality=95, subsampling=0)
    return len(now)


def check(k):
    now, then, ref = os.path.join(OUT, *k, "port"), os.path.join(KEPT, *k), os.path.join(OUT, *k, "ref")
    both = sorted(set(frames(now, "frame-")) & set(frames(then, "frame-")))
    if not both:
        return k, None
    refs = set(frames(ref, "ref-"))
    off, example, seen = [0] * (BW * BH), [None] * (BW * BH), 0
    for f in both[:: max(1, len(both) // MOST)]:
        a, b = load(os.path.join(then, f"frame-{f}.jpg")), load(os.path.join(now, f"frame-{f}.png"))
        if f in refs:
            r = load(os.path.join(ref, f"ref-{f}.png"))
            old, new = spots(a, r), spots(b, r)
            if sum(old) / len(old) > 14 or sum(new) / len(new) > 14:
                continue  # another scene: the runs have drifted apart
            for i, (x, y) in enumerate(zip(old, new)):
                if x < 35 and y > x + 18 and y > 1.6 * x:
                    off[i] += 1
                    example[i] = f
                elif y < 35 and x > y + 18 and x > 1.6 * y:
                    off[i] -= 1  # better now
        else:
            for i, x in enumerate(spots(a, b)):  # nothing to say which is right
                if x > 25:
                    off[i] += 1
                    example[i] = f
        seen += 1
    most = max(off)
    if seen < 3 or most < 2:
        return k, ()
    i = off.index(most)
    return k, (most / seen * min(most, 8), most, seen, example[i], (i % BW * 8, i // BW * 8), bool(refs))


def sheet(rows):
    w, h, cols = 200, 150, 2
    im = Image.new("RGB", ((3 * w + 12) * cols, (h + 14) * ((len(rows) + cols - 1) // cols)))
    d = ImageDraw.Draw(im)
    for n, (k, (_, _, _, f, (x, y), _)) in enumerate(rows):
        left, top = n % cols * (3 * w + 12), n // cols * (h + 14)
        cx, cy = min(max(x - 120, 0), 400), min(max(y - 90, 0), 300)
        for j, (name, p) in enumerate((("then", os.path.join(KEPT, *k, f"frame-{f}.jpg")),
                                       ("now", os.path.join(OUT, *k, "port", f"frame-{f}.png")),
                                       ("original", os.path.join(OUT, *k, "ref", f"ref-{f}.png")))):
            if not os.path.exists(p):
                continue
            c = Image.open(p).convert("RGB").resize((640, 480)).crop((cx, cy, cx + 240, cy + 180)).resize((w, h))
            im.paste(c, (left + j * w, top + 14))
            sx, sy = left + j * w + (x - cx) * w // 240, top + 14 + (y - cy) * h // 180
            d.rectangle((sx - 4, sy - 4, sx + 10, sy + 10), outline=(255, 0, 255))
            d.text((left + j * w + 2, top + 1), f"{':'.join(k)} {f} {name}" if j == 0 else name, fill=(255, 255, 0))
    path = os.path.join(KEPT, "spots.png")
    im.save(path)
    return path


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ("check", "save"):
        sys.exit(__doc__)
    todo = tests(sys.argv[2:])
    with Pool(3) as pool:
        if sys.argv[1] == "save":
            print(f"{sum(pool.map(save, todo))} pictures of {len(todo)} tests kept in {KEPT}")
            return
        done = pool.map(check, todo)
    new = [k for k, r in done if r is None]
    found = sorted(((k, r) for k, r in done if r), key=lambda x: -x[1][0])
    for k, (score, most, seen, f, (x, y), ref) in found:
        print(f"{score:5.1f}  {':'.join(k):34} off in {most} of {seen} pictures at {x},{y}, e.g. {f}"
              + ("" if ref else "  (no original: changed, not wrong)"))
    print(f"{len(done) - len(new)} tests compared, {len(found)} with a spot to look at"
          + (f"; no kept pictures: {len(new)}" if new else ""))
    if found:
        print("sheet of the first 16:", sheet(found[:16]))


if __name__ == "__main__":
    main()
