#!/usr/bin/env python3
"""Tile wii/shots/frame-*.png into one labelled contact sheet.
Usage: contact.py <shots-dir> <out.png> [columns]"""
import glob, os, sys
from PIL import Image, ImageDraw
files = sorted(glob.glob(os.path.join(sys.argv[1], "frame-*.png")))
cols = int(sys.argv[3]) if len(sys.argv) > 3 else 4
W, H = 320, 240
rows = (len(files) + cols - 1) // cols
sheet = Image.new("RGB", (cols * W, rows * H))
for i, f in enumerate(files):
    im = Image.open(f).resize((W, H))
    ImageDraw.Draw(im).text((4, 2), os.path.basename(f)[6:11], fill=(255, 255, 0))
    sheet.paste(im, ((i % cols) * W, (i // cols) * H))
sheet.save(sys.argv[2])
