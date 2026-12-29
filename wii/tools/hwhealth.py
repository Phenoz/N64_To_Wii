#!/usr/bin/env python3
"""Speed, sound and lock-ups of tests run on the Wii, next to Dolphin's runs.

    wii/tools/hwhealth.py [--out FILE] <game>[:test,test...] ...

For each test with a Wii log (wii/out/hw-logs/<game>/<test>.log, from
hw-batch.sh collect) and, if there is one, Dolphin's log of the same test
(wii/out/<game>/<test>/port/run.log, else <game>-ff), it reads the lines the
runtime prints by itself:

  "n64rt: retrace R  gfx tasks G  swaps S ..."  about once a second (every 60
      vertical retraces): the game's frame rate is 60 * dS / dR
      less its "repeated N": swaps that showed the last picture again as the
      next was not ready (both BattleTanx games)
      its "shown N" counts the different pictures that reached the TV: with
      in-between pictures (fps=60) twice or three times the game's own
  "n64rt audio: block B, peak P, V voices"     the loudest sample lately
  "n64rt audio: N gaps in the last 250 blocks"  times the game's sound ran
      out, in 4 seconds (logs since 2026-12-29; no line: none). Writing a
      screenshot makes some (5 to 10), so only the 4 seconds without one count.
  "GPU did not finish"                         a GPU lock-up

over the stretch where the test takes screenshots (from the first to the last
"IMGEND", in the game's frames), leaving out each second in which a
screenshot was written (the Wii stalls while it writes one to the card).

"on TV" is the pictures a second the TV showed, and in its slowest tenth
(logs since 2026-12-26).

"slowest" is the rate of the slowest tenth of those seconds: a race that
holds its rate but for the busy places shows there, not in the median.

A test is marked SLOW when its frame rate on the Wii is under 90% of
Dolphin's (Dolphin runs at full speed, so its rate is the game's own), DIPS
when only its slowest tenth is (under 90% of Dolphin's slowest tenth),
QUIET when the Wii's sound peaks at under a third of Dolphin's (or is
silent where Dolphin's is not), GAPS when its sound ran out 4 times or more
in any 4 seconds without a screenshot, DROPS when in-between pictures are on and
fewer reached the TV than in Dolphin (the median or the slowest tenth under
90%), and LOCKUP when the GPU stopped. Without a
Dolphin run, only the Wii's numbers are shown.
"""
import os
import re
import statistics
import sys

WII = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(WII, "out")

RE_RETRACE = re.compile(r"n64rt: retrace (\d+)\b.*?\bswaps (\d+)")
RE_SHOWN = re.compile(r"n64rt: retrace \d+\b.*\bshown (\d+)")
RE_REPEATED = re.compile(r"n64rt: retrace \d+\b.*\brepeated (\d+)")
RE_AUDIO = re.compile(r"n64rt audio: block \d+, peak (\d+)")
RE_GAPS = re.compile(r"n64rt audio: (\d+) gaps in the last")
RE_IMGEND = re.compile(r"\bIMGEND (\d+)\s*$")


def strip(line):
    # Dolphin's log: "... OSREPORT_HLE]: 8069423c->8069421c| text".
    i = line.find("| ")
    return line[i + 2:] if "OSREPORT" in line and i >= 0 else line


def measure(path):
    """(fps, peak, lockups, seconds measured, slowest fps, shown, slowest shown, fps=60 on, gaps)
    for one run's log, or None."""
    try:
        lines = [strip(l.rstrip("\n")) for l in open(path, errors="replace")]
    except OSError:
        return None
    shots = [int(m.group(1)) for l in lines for m in [RE_IMGEND.search(l)] if m]
    if not shots:
        return None
    first, last = min(shots), max(shots)
    lockups = sum("GPU did not finish" in l for l in lines)
    rates, dumpRates, peaks, shown, gaps = [], [], [], [], []
    interp = any("setting fps=60" in l for l in lines)
    prev = None          # (retrace, swaps, shown) of the last counter line
    dumped = False       # a screenshot written since that line
    quiet = False        # none written since the last sound line
    started = False      # the first screenshot is done
    for l in lines:
        if l.startswith("IMG"):
            dumped, quiet = True, False
            m = RE_IMGEND.search(l)
            if m:
                f = int(m.group(1))
                if f == first:
                    started = True
                if f == last:
                    break
            continue
        m = RE_RETRACE.search(l)
        if m:
            r, s = int(m.group(1)), int(m.group(2))
            m = RE_REPEATED.search(l)
            if m:
                s -= int(m.group(1))  # the last picture again: not a new one
            m = RE_SHOWN.search(l)
            n = int(m.group(1)) if m else None
            if started and prev and r > prev[0]:
                (dumpRates if dumped else rates).append(60.0 * (s - prev[1]) / (r - prev[0]))
                if not dumped and n is not None and prev[2] is not None:
                    shown.append(60.0 * (n - prev[2]) / (r - prev[0]))
            prev, dumped = (r, s, n), False
            continue
        m = RE_AUDIO.search(l)
        if m and started:
            peaks.append(int(m.group(1)))
            gaps.append(0 if quiet else None)  # (None: with a screenshot)
            quiet = True
        m = RE_GAPS.search(l)
        if m and gaps and gaps[-1] is not None:
            gaps[-1] = int(m.group(1))
    peak = max(peaks) if peaks else None
    gap = max((g for g in gaps if g is not None), default=None)
    if not rates:
        # A screenshot in every second: timed across them, shown but not judged.
        return (statistics.median(dumpRates) if dumpRates else None, peak, lockups, 0, None, None, None, interp, gap)
    return (statistics.median(rates), peak, lockups, len(rates), sorted(rates)[len(rates) // 10],
            statistics.median(shown) if shown else None, sorted(shown)[len(shown) // 10] if shown else None, interp, gap)


def dolphin_log(game, test):
    for d in (game, game + "-ff"):
        p = os.path.join(OUT, d, test, "port", "run.log")
        if os.path.exists(p):
            return p
    return None


def fmt(x, spec):
    return "-" if x is None else format(x, spec)


def main(argv):
    out = None
    if argv[:1] == ["--out"]:
        out, argv = argv[1], argv[2:]
    if not argv:
        sys.exit(__doc__)
    rows = []
    for spec in argv:
        game, _, tests = spec.partition(":")
        logs = os.path.join(OUT, "hw-logs", game)
        names = tests.split(",") if tests else sorted(
            f[:-4] for f in os.listdir(logs) if f.endswith(".log")) if os.path.isdir(logs) else []
        for t in names:
            w = measure(os.path.join(logs, t + ".log"))
            dp = dolphin_log(game, t)
            d = measure(dp) if dp else None
            flags = []
            if w is None:
                rows.append((game, t, "-", "-", "-", "-", "-", "-", "-", "-", "no screenshots in the Wii log"))
                continue
            wf, wp, wl, wn, wlow, ws, wslow, interp, wgap = w
            ds, dslow = (d[5], d[6]) if d else (None, None)
            df, dpk = (d[0], d[1]) if d else (None, None)
            speed = 100.0 * wf / df if wf and df else None
            if speed is not None and speed < 90 and wn > 0:
                flags.append("SLOW")
            elif wlow is not None and d and d[4] and wlow < 0.9 * d[4]:
                flags.append("DIPS")
            if dpk and (wp is None or wp < dpk / 3):
                flags.append("QUIET")
            if wgap is not None and wgap >= 4:
                flags.append("GAPS x%d" % wgap)
            if interp and ws is not None and ds and (ws < 0.9 * ds or wslow < 0.9 * dslow):
                flags.append("DROPS")
            if wl:
                flags.append("LOCKUP x%d" % wl)
            note = "" if wn else " (timed across screenshots, not judged)"
            rows.append((game, t, fmt(wf, ".1f"), fmt(wlow, ".1f"),
                         "-" if ws is None else "%.0f / %.0f" % (ws, wslow), fmt(df, ".1f"),
                         "-" if ds is None else "%.0f / %.0f" % (ds, dslow), fmt(speed, ".0f") + note,
                         fmt(wp, "d"), fmt(dpk, "d"), " ".join(flags) or "ok"))
    head = ["game", "test", "fps Wii", "slowest", "on TV", "fps Dolphin", "on TV (Dolphin)", "speed %", "sound peak Wii",
            "sound peak Dolphin", "result"]
    text = ["| " + " | ".join(head) + " |", "|" + "---|" * len(head)]
    text += ["| " + " | ".join(r) + " |" for r in rows]
    bad = [r for r in rows if r[-1] != "ok"]
    text.append("")
    text.append("%d test(s), %d flagged." % (len(rows), len(bad)))
    report = "\n".join(text) + "\n"
    if out:
        with open(out, "w") as f:
            f.write("# Speed, sound and lock-ups on the Wii (hwhealth.py)\n\n" + report)
    sys.stdout.write(report)


if __name__ == "__main__":
    main(sys.argv[1:])
