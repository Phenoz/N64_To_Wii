#!/usr/bin/env python3
"""Compare a test's sound with the original's.

The reference run records the original's sound to ref-audio.wav
(run-reference.sh); a Dolphin run of the port dumps its own to
wii/dolphin-user/Dump/Audio/*_dspdump.wav (run-headless.sh, which deletes the
previous dump when the next run starts: copy it first). The two runs keep
different time (loads, emulator clocks), so each window of the original's
sound is matched with the stretch of the port's that it fits best, by the
loudness envelope (20 ms steps) within a few seconds either way.

Prints, per window: the offset found (port minus original, seconds), how
well the envelopes match there (correlation, 1 = the same shape), the
loudness of each side (RMS) and the strongest frequency band of each. A
window where one side is silent and the other not, or the match is poor, is
marked. Writes a picture with the two spectrograms, the port's shifted by
the offsets found, one above the other.

Usage: audiocompare.py <ref-audio.wav> <port-dump.wav> <out.png> [window seconds]
"""
import struct
import sys

import numpy as np
from PIL import Image


def load(path):
    raw = open(path, "rb").read()
    rate = struct.unpack_from("<I", raw, 24)[0]
    chans = struct.unpack_from("<H", raw, 22)[0]
    start = raw.index(b"data") + 8
    n = (len(raw) - start) // (2 * chans) * (2 * chans)
    pcm = np.frombuffer(raw[start:start + n], dtype="<i2").reshape(-1, chans).astype(np.float64)
    return rate, pcm.mean(axis=1)


def resample(x, rate, to):
    if rate == to:
        return x
    t = np.arange(0, len(x) / rate, 1 / to)
    return np.interp(t, np.arange(len(x)) / rate, x)


RATE = 32000
HOP = RATE // 50  # 20 ms


def envelope(x):
    n = len(x) // HOP
    return np.sqrt((x[:n * HOP].reshape(n, HOP) ** 2).mean(axis=1))


def bands(x):
    """Share of the sound in low (<300 Hz), middle (300-3000) and high bands."""
    if len(x) < 1024:
        return "-"
    spec = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
    f = np.fft.rfftfreq(len(x), 1 / RATE)
    tot = spec.sum() + 1e-9
    lo, mid = spec[f < 300].sum() / tot, spec[(f >= 300) & (f < 3000)].sum() / tot
    return f"{lo * 100:3.0f}/{mid * 100:3.0f}/{(1 - lo - mid) * 100:3.0f}"


def spectrogram(x, n=1024, hop=HOP * 5):
    frames = [np.abs(np.fft.rfft(x[i:i + n] * np.hanning(n)))[:n // 4] for i in range(0, max(0, len(x) - n), hop)]
    if not frames:
        return np.zeros((n // 4, 1))
    return 20 * np.log10(np.array(frames).T + 1.0)


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    win = float(sys.argv[4]) if len(sys.argv) > 4 else 5.0
    r1, ref = load(sys.argv[1])
    r2, port = load(sys.argv[2])
    ref, port = resample(ref, r1, RATE), resample(port, r2, RATE)
    print(f"original {len(ref) / RATE:.1f} s ({r1} Hz), port {len(port) / RATE:.1f} s ({r2} Hz)")
    e1, e2 = envelope(ref), envelope(port)
    loud = max(np.percentile(e1, 99), np.percentile(e2, 99), 1.0)
    quiet = loud * 0.02
    w = int(win * 50)
    search = int(4 * 50)
    prev = 0
    shifted = np.zeros_like(ref)
    print(f"{'time':>6} {'offset':>7} {'match':>6} {'rms orig':>9} {'rms port':>9}  bands orig   bands port   (low/mid/high %)")
    flagged = 0
    for s in range(0, len(e1) - w + 1, w):
        a = e1[s:s + w]
        best, lag = -2.0, prev
        if a.max() > quiet:
            # Search around the last offset found, a few seconds either way.
            for d in range(prev - search, prev + search + 1):
                if s + d < 0 or s + d + w > len(e2):
                    continue
                b = e2[s + d:s + d + w]
                if a.std() < 1e-9 or b.std() < 1e-9:
                    continue
                c = float(np.corrcoef(a, b)[0, 1])
                if c > best:
                    best, lag = c, d
            if best > 0.5:
                prev = lag
        lag = prev if best <= 0.5 else lag
        p0 = (s + lag) * HOP
        seg1 = ref[s * HOP:(s + w) * HOP]
        seg2 = port[max(0, p0):max(0, p0) + w * HOP]
        if len(seg2) == len(seg1):
            shifted[s * HOP:(s + w) * HOP] = seg2
        elif len(seg2):
            shifted[s * HOP:s * HOP + len(seg2)] = seg2
        rms1, rms2 = np.sqrt((seg1 ** 2).mean()), np.sqrt((seg2 ** 2).mean()) if len(seg2) else 0.0
        mark = ""
        if min(rms1, rms2) < quiet and max(rms1, rms2) > quiet * 3:
            mark = "  <- silent on one side"
        elif rms1 > quiet * 2 and best < 0.5:
            mark = "  <- poor match"
        elif rms1 > quiet * 2 and not 0.5 < rms2 / rms1 < 2.0:
            mark = "  <- loudness differs"
        flagged += bool(mark)
        print(f"{s / 50:5.0f}s {lag / 50:+6.2f}s {best:6.2f} {rms1:9.0f} {rms2:9.0f}  {bands(seg1):>11}  {bands(seg2):>11}{mark}")
    print(f"{flagged} window(s) marked")
    s1, s2 = spectrogram(ref), spectrogram(shifted)
    # 60 dB below the loudest bin is black.
    top = max(s1.max(), s2.max(), 1.0)
    img = np.vstack([s1[::-1], np.full((4, s1.shape[1]), top), s2[::-1]])
    Image.fromarray((np.clip((img - (top - 60)) / 60, 0, 1) * 255).astype(np.uint8)).save(sys.argv[3])
    print(f"spectrograms (original above, port below, aligned): {sys.argv[3]}")


main()
