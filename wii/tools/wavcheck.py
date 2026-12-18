#!/usr/bin/env python3
"""Sanity-check an audio dump from a headless Dolphin run.

Dolphin is killed rather than closed, so the WAV header's sizes are not
filled in: the samples are read from the data chunk to the end of the file.
Prints level statistics per 2 seconds and writes a spectrogram PNG.

Usage: wavcheck.py <dump.wav> <out.png> [fixed.wav]
"""
import struct
import sys

import numpy as np
from PIL import Image

raw = open(sys.argv[1], "rb").read()
rate = struct.unpack_from("<I", raw, 24)[0]
start = raw.index(b"data") + 8
pcm = np.frombuffer(raw[start:start + (len(raw) - start) // 4 * 4], dtype="<i2").reshape(-1, 2)
print(f"{rate} Hz, {len(pcm) / rate:.1f} s")
if len(sys.argv) > 3:
    import wave
    with wave.open(sys.argv[3], "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate); w.writeframes(pcm.tobytes())

mono = pcm.astype(np.float64).mean(axis=1)
step = rate * 2
for i in range(0, len(mono) - step + 1, step):
    seg = pcm[i:i + step].astype(np.float64)
    m = mono[i:i + step]
    spec = np.abs(np.fft.rfft(m * np.hanning(len(m))))
    flat = np.exp(np.mean(np.log(spec[50:] + 1e-9))) / (np.mean(spec[50:]) + 1e-9)
    clip = np.mean(np.abs(seg) >= 32767)
    print(f"{i / rate:5.0f}s  rms L {np.sqrt((seg[:, 0] ** 2).mean()):7.0f} R {np.sqrt((seg[:, 1] ** 2).mean()):7.0f}"
          f"  peak {np.abs(seg).max():6.0f}  dc {m.mean():6.1f}  clipped {clip * 100:.2f}%"
          f"  flatness {flat:.3f}  top {np.argmax(spec[20:]) / 2 + 10:.0f} Hz")

N, HOP = 2048, 512
frames = [np.abs(np.fft.rfft(mono[i:i + N] * np.hanning(N)))[:N // 4] for i in range(0, len(mono) - N, HOP)]
S = 20 * np.log10(np.array(frames).T + 1.0)
S = np.clip((S - S.max() + 80) / 80, 0, 1)[::-1]
Image.fromarray((S * 255).astype(np.uint8)).resize((1600, 512)).save(sys.argv[2])
