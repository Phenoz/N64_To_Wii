#!/usr/bin/env python3
"""Pictures that flash by: every in-between picture of the 60 fps setting.

  wii/tools/framedump.py <game> <test> [sheet.png]          record and look
      e.g. sk1 race-4p+60fps+speed+stamp (tools/test_script.sh)
  wii/tools/framedump.py --look <folder> [sheet.png]        a recording again

fps60check.py judges single in-between pictures of the frames a test takes. A
fault that is there for one picture in a thousand (Tony Hawk's floor, gone for
1/60 s now and then at 60 fps, 2026-12-30) is only seen in all of them. This
runs the test in Dolphin with its frame dump on, and looks for pictures that do
not fit between the one before and the one after. (The dump keeps one picture
of every two retraces, so with "stamp" the port shows the in-between ones only:
a 30-a-second game's are all there, of a 20-a-second game's two the second
always and the first every other time.) It says how many of the frames it saw: `stray`, the dots whose
colour neither neighbour has near them, of 160 x 120; and `there and back`,
pictures further from both neighbours than those are from each other. The
number of each (script line "stamp") is the test's frame and which in-between
picture it is, 0 the game's own. The sheet shows the worst with their
neighbours. The test script should have its "shot" lines at the start and the
end of the part to look at: writing one holds the game up. The recording (about
250 KB a picture) is deleted afterwards when it is this tool's own.
"""
import glob
import os
import re
import shutil
import subprocess
import sys
from multiprocessing import Pool

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
WII = os.path.dirname(HERE)


def number(p):
    return int(re.findall(r"(\d+)\.png", p)[0])


def stamp(im):
    """The test frame and which picture of it, from the top lines."""
    a = np.asarray(im.convert("L").crop((0, 0, im.width, 8))).astype(int)
    row, k = a[3], im.width / 640.0
    bits = [row[int((80 + 16 * b + 8) * k)] > 128 for b in range(27)]
    if bits[:3] != [True, False, True]:
        return None
    v = 0
    for b in bits[3:]:
        v = v * 2 + int(b)
    return v // 4, v % 4


def chunk(job):
    files, first, last = job
    lo = max(first - 1, 0)
    full = [Image.open(f).convert("RGB") for f in files[lo:last + 1]]
    marks = [stamp(i) for i in full]
    ims = [i.crop((0, 16, i.width, i.height)).resize((160, 120), Image.BOX) for i in full]
    mn = [np.asarray(x.filter(ImageFilter.MinFilter(5))).astype(int) for x in ims]
    mx = [np.asarray(x.filter(ImageFilter.MaxFilter(5))).astype(int) for x in ims]
    ar = [np.asarray(x).astype(int) for x in ims]
    out = []
    for k in range(first, last):
        i = k - lo
        if i < 1 or i + 1 >= len(ims):
            continue
        stray = int(((ar[i] < np.minimum(mn[i - 1], mn[i + 1]) - 24)
                     | (ar[i] > np.maximum(mx[i - 1], mx[i + 1]) + 24)).any(axis=2).sum())
        out.append((k, stray, abs(ar[i - 1] - ar[i]).mean(), abs(ar[i] - ar[i + 1]).mean(),
                    abs(ar[i - 1] - ar[i + 1]).mean(), marks[i]))
    return out


def look(folder, sheet):
    files = sorted(glob.glob(folder + "/framedump_*.png"), key=number)[:-1]  # (the last may be cut short)
    if len(files) < 3:
        sys.exit(f"no recording in {folder}")
    jobs = [(files, i, min(i + 30, len(files) - 1)) for i in range(1, len(files) - 1, 30)]
    with Pool(3) as pool:
        rows = sum(pool.map(chunk, jobs, chunksize=1), [])
    back = {r[0] for r in rows if min(r[2], r[3]) > 1 and r[4] < 0.75 * min(r[2], r[3])}
    bad = sorted((r for r in rows if r[0] in back or r[1] > 600), key=lambda r: -r[1])
    seen = {r[5][0] for r in rows if r[5] and r[5][1]}
    own = {r[5][0] for r in rows if r[5] and not r[5][1]} - seen
    if seen:
        own = {f for f in own if f > min(seen)}
        print(f"in-between pictures of {len(seen)} frames, {min(seen)} to {max(seen)}; {len(own)} frames without")
    print(f"{len(files)} pictures, {sum(r[2] < .02 for r in rows)} the same as the one before; "
          f"{len(back)} there and back, {len(bad)} that do not fit")
    for r in bad[:20] or sorted(rows, key=lambda r: -r[1])[:3]:
        where = f"frame {r[5][0]} picture {r[5][1]}" if r[5] else "no number"
        print(f"  recorded {number(files[r[0]])}: {where}, stray {r[1]}, from the one before {r[2]:.1f}, "
              f"to the next {r[3]:.1f}, those two {r[4]:.1f}{', there and back' if r[0] in back else ''}")
    if sheet and bad:
        im = Image.new("RGB", (3 * 404, 304 * min(len(bad), 6)))
        d = ImageDraw.Draw(im)
        for j, r in enumerate(bad[:6]):
            for i in range(3):
                im.paste(Image.open(files[r[0] - 1 + i]).convert("RGB").resize((400, 300)), (i * 404, j * 304))
            d.text((408, j * 304 + 286), str(r[5]), fill=(255, 255, 0))
        im.save(sheet)
        print("sheet:", sheet)
    return len(bad)


def main():
    a = sys.argv[1:]
    if len(a) >= 2 and a[0] == "--look":
        sys.exit(1 if look(a[1], a[2] if len(a) > 2 else None) else 0)
    if len(a) < 2:
        sys.exit(__doc__)
    lane = os.environ.get("N64RT_LANE")
    dump = os.path.join(WII, f"out/lane{lane}/dolphin" if lane else "dolphin-user", "Dump/Frames")
    if os.path.isdir(dump):
        shutil.rmtree(dump)
    env = dict(os.environ, N64RT_DOLPHIN_ARGS="-C Dolphin.Movie.DumpFrames=True -C Dolphin.Movie.DumpFramesSilent=True "
               "-C Graphics.Settings.DumpFramesAsImages=True -C Graphics.Settings.PNGCompressionLevel=1")
    env.setdefault("N64RT_FF", "1")
    r = subprocess.run([os.path.join(HERE, "run-tests.sh"), a[0], a[1]], env=env, capture_output=True, text=True)
    print("\n".join(l.strip() for l in r.stdout.split("\n") if "PASS" in l or "FAIL" in l) or r.stdout[-600:])
    # Where the port took it for a jump of the camera, or of one player's.
    log = open(os.path.join(os.path.dirname(os.path.dirname(dump)), "run.log"), errors="replace").read()
    cuts = re.findall(r"in-between: (frame \d+, view .*?cut)\b", log)
    print(f"{len(cuts)} camera cuts" + "".join("\n  " + c for c in cuts[:8]))
    if len(a) > 2:
        open(os.path.splitext(a[2])[0] + ".txt", "w").write(
            "\n".join(re.findall(r"in-between: (frame \d+, view .*)", log)) + "\n")
    n = look(dump, a[2] if len(a) > 2 else None)
    shutil.rmtree(dump)
    sys.exit(1 if n else 0)


if __name__ == "__main__":
    main()
