#!/usr/bin/env python3
"""Contact sheet of reference screenshots. Usage: sheet.py <dir> <out.png> [columns]"""
import glob, os, sys
from PIL import Image, ImageDraw
fs = sorted(glob.glob(os.path.join(sys.argv[1], "ref-*.png")))
cols = int(sys.argv[3]) if len(sys.argv) > 3 else 8
rows = (len(fs) + cols - 1) // cols
sheet = Image.new("RGB", (320 * cols, 240 * rows))
for i, f in enumerate(fs):
    im = Image.open(f).convert("RGB").resize((320, 240))
    ImageDraw.Draw(im).text((4, 2), os.path.basename(f)[4:9], fill=(255, 255, 0))
    sheet.paste(im, ((i % cols) * 320, (i // cols) * 240))
sheet.save(sys.argv[2])
