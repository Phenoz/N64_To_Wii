#!/usr/bin/env python3
"""Turn the framebuffer dumps a Wii build writes to the Dolphin log
("IMG <frame> <row> <chunk> <hex>") into PNG files. A log from a real Wii
(over the network or on the card) has them as QOI images instead, in base64
lines ("IMQ <frame> <w> <h> <part> <base64>", gfx_gx.c).

Usage: log2png.py <dolphin-log> <output-dir>
"""
import base64
import os
import re
import sys

from PIL import Image

log_path, out_dir = sys.argv[1], sys.argv[2]
os.makedirs(out_dir, exist_ok=True)

# 320x240 (every other pixel and line), saved doubled to 640x480; a test
# with "fullres" dumps the whole frame (640x480 or so), saved as it is. The
# size is read from the rows and chunks each frame has. With the 240p setting
# the whole frame is 640x240: its lines are doubled.
CHUNK = 32
frames, size = {}, {}
pat = re.compile(r"IMG (\d+) (\d+) (\d+) ([0-9a-f]+)")
qpat = re.compile(r"IMQ (\d+) (\d+) (\d+) (\d+) ([A-Za-z0-9+/=]+)")
qoi_parts, qoi_size = {}, {}


def qoi_decode(data, w, h):
    """QOI (qoiformat.org) to RGB bytes; what is missing at the end stays black."""
    out = bytearray(w * h * 3)
    index = [(0, 0, 0, 0)] * 64
    r, g, b, a = 0, 0, 0, 255
    p, i, n, run = 14, 0, w * h, 0
    while i < n and p < len(data):
        if run:
            run -= 1
        else:
            op = data[p]
            p += 1
            if op == 0xFE:
                r, g, b = data[p], data[p + 1], data[p + 2]
                p += 3
            elif op == 0xFF:
                r, g, b, a = data[p], data[p + 1], data[p + 2], data[p + 3]
                p += 4
            elif op >> 6 == 0:
                r, g, b, a = index[op]
            elif op >> 6 == 1:
                r = (r + (op >> 4 & 3) - 2) & 255
                g = (g + (op >> 2 & 3) - 2) & 255
                b = (b + (op & 3) - 2) & 255
            elif op >> 6 == 2:
                vg = (op & 63) - 32
                d = data[p]
                p += 1
                r = (r + vg + (d >> 4) - 8) & 255
                g = (g + vg) & 255
                b = (b + vg + (d & 15) - 8) & 255
            else:
                run = op & 63
            index[(r * 3 + g * 5 + b * 7 + a * 11) % 64] = (r, g, b, a)
        out[i * 3:i * 3 + 3] = bytes((r, g, b))
        i += 1
    return bytes(out)


video240 = False
for line in open(log_path, errors="replace"):
    if "n64rt: video 240p" in line:
        video240 = True
    q = qpat.search(line)
    if q:
        frame = int(q[1])
        qoi_size[frame] = (int(q[2]), int(q[3]))
        qoi_parts.setdefault(frame, {})[int(q[4])] = q[5]
        continue
    m = pat.search(line)
    if not m:
        continue
    # A line another thread's message cut short: keep the whole bytes.
    hexdata = m[4][:len(m[4]) // 6 * 6]
    frame, y, chunk, data = int(m[1]), int(m[2]), int(m[3]), bytes.fromhex(hexdata)
    frames.setdefault(frame, []).append((y, chunk, data))
    w, h = size.get(frame, (0, 0))
    size[frame] = (max(w, (chunk + 1) * CHUNK), max(h, y + 1))


def enlarged(img):
    W, H = img.size
    if W == 320:
        return img.resize((W * 2, H * 2), Image.NEAREST)
    return img.resize((W, H * 2), Image.NEAREST) if video240 and H <= 264 else img


for frame, parts in sorted(qoi_parts.items()):
    W, H = qoi_size[frame]
    data, damaged = b"", 0
    for k in sorted(parts):
        # A line that came through damaged (a send repeated or cut short):
        # the picture is wrong from there on, so say so.
        try:
            data += base64.b64decode(parts[k], validate=True)
        except ValueError:
            damaged += 1
    missing = max(parts) + 1 - len(parts) + damaged
    img = Image.frombytes("RGB", (W, H), qoi_decode(data, W, H))
    path = os.path.join(out_dir, f"frame-{frame:05d}.png")
    enlarged(img).save(path)
    print(f"{path}  ({len(set(img.getdata()))} distinct colours)" + (f", {missing} parts missing or damaged" if missing else ""))
    frames.pop(frame, None)

for frame, parts in sorted(frames.items()):
    W, H = size[frame]
    W, H = (320, 240) if W <= 320 and H <= 240 else (max(W, 640), max(H, 240 if video240 else 480))
    buf = bytearray(W * H * 3)
    for y, chunk, data in parts:
        off = (y * W + chunk * CHUNK) * 3
        buf[off:off + len(data)] = data[:max(0, (W - chunk * CHUNK) * 3)]
    path = os.path.join(out_dir, f"frame-{frame:05d}.png")
    img = Image.frombytes("RGB", (W, H), bytes(buf))
    enlarged(img).save(path)
    colours = len(set(img.getdata()))
    print(f"{path}  ({colours} distinct colours)")
if not frames and not qoi_parts:
    print("no framebuffer dumps found in log")
