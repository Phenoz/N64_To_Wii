#!/usr/bin/env python3
"""Which notes and instruments are in a test's sound, against the original's.

audiocompare.py follows the loudness; an instrument missing from a tune hardly
changes that, and music that starts at another moment looks like a bad match.
This one compares what is heard: the energy in each semitone from 65 Hz to
8 kHz, ten times a second. Each 10 s of the original's sound is looked for
anywhere within 40 s in the port's, so timing does not matter.

Prints per window: where it was found, how alike the two are (1 = the same
notes at the same loudness; two different tunes give 0.3-0.6), and the
frequencies the original has and the port lacks ("-", 12 dB weaker or more)
or the other way round ("+"), loudest first.

Usage: notecompare.py <ref-audio.wav> <port-dump.wav> [window seconds]
"""
import struct
import sys

import numpy as np

RATE = 16000
HOP = RATE // 10
N = 4096
NOTES = 65.4 * 2 ** (np.arange(84) / 12)


def load(path):
    raw = open(path, "rb").read()
    rate = struct.unpack_from("<I", raw, 24)[0]
    chans = struct.unpack_from("<H", raw, 22)[0]
    start = raw.index(b"data") + 8
    n = (len(raw) - start) // (2 * chans) * (2 * chans)
    x = np.frombuffer(raw[start:start + n], dtype="<i2").reshape(-1, chans).astype(np.float32).mean(axis=1)
    # Band-limited to the new rate first (a plain average over the ratio).
    t = np.arange(0, len(x) / rate, 1 / RATE)
    if rate > RATE:
        k = max(1, round(rate / RATE))
        x = np.convolve(x, np.ones(k) / k, "same")
    return np.interp(t, np.arange(len(x)) / rate, x)


def notes(x):
    """Energy per semitone, a row every 0.1 s."""
    f = np.fft.rfftfreq(N, 1 / RATE)
    band = np.round(12 * np.log2(np.maximum(f, 1) / NOTES[0])).astype(int)
    keep = (band >= 0) & (band < len(NOTES))
    win = np.hanning(N)
    out = np.zeros((max(1, (len(x) - N) // HOP + 1), len(NOTES)))
    for i in range(len(out)):
        s = np.abs(np.fft.rfft(x[i * HOP:i * HOP + N] * win, N)) ** 2
        np.add.at(out[i], band[keep], s[keep])
    return out


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    win = int(float(sys.argv[3]) * 10) if len(sys.argv) > 3 else 100
    a, b = notes(load(sys.argv[1])), notes(load(sys.argv[2]))
    top = max(np.percentile(a, 99.9), 1.0)
    la, lb = np.log10(1 + a / top * 1e4), np.log10(1 + b / top * 1e4)  # 40 dB
    scores, missing = [], np.zeros(len(NOTES))
    for s in range(0, len(la) - win + 1, win):
        w = la[s:s + win]
        n1 = np.linalg.norm(w)
        if n1 < 0.15 * np.sqrt(w.size):
            continue
        best, at = -1.0, 0
        for p in range(max(0, s - 400), min(len(lb) - win, s + 400) + 1):
            v = lb[p:p + win]
            n2 = np.linalg.norm(v)
            c = float((w * v).sum() / (n1 * n2)) if n2 > 0 else 0.0
            if c > best:
                best, at = c, p
        e1, e2 = a[s:s + win].mean(axis=0), b[at:at + win].mean(axis=0)
        # Neighbours count too: a note between two semitones may fall in either.
        wide = lambda e: np.maximum(e, np.maximum(np.r_[e[1:], 0], np.r_[0, e[:-1]]))
        floor = e1.max() * 1e-3
        lack = [i for i in np.argsort(-e1) if e1[i] > floor and wide(e2)[i] < e1[i] / 16][:8]
        more = [i for i in np.argsort(-e2) if e2[i] > floor and wide(e1)[i] < e2[i] / 16][:8]
        scores.append(best)
        print(f"{s / 10:5.0f}s  at {at / 10 - s / 10:+6.1f}s  alike {best:.2f}"
              f"{'  -' + ','.join('%.0f' % NOTES[i] for i in lack) if lack else ''}"
              f"{'  +' + ','.join('%.0f' % NOTES[i] for i in more) if more else ''}")
    print(f"alike {np.mean(scores) if scores else 0:.2f} over {len(scores)} windows")


main()
