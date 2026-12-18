#!/usr/bin/env python3
"""Speed, sound and lock-ups of tests run on the Wii, next to Dolphin's runs.

    wii/tools/hwhealth.py [--out FILE] <game>[:test,test...] ...

For each test with a Wii log (wii/out/hw-logs/<game>/<test>.log, from
hw-batch.sh collect) and, if there is one, Dolphin's log of the same test
(wii/out/<game>/<test>/port/run.log, else <game>-ff), it reads the lines the
runtime prints by itself:

  "n64rt: retrace R  gfx tasks G  swaps S ..."  about once a second (every 60
      vertical retraces): the game's frame rate is 60 * dS / dR
  "n64rt audio: block B, peak P, V voices"     the loudest sample lately
  "GPU did not finish"                         a GPU lock-up

over the stretch where the test takes screenshots (from the first to the last
"IMGEND", in the game's frames), leaving out each second in which a
screenshot was written (the Wii stalls while it writes one to the card).

A test is marked SLOW when its frame rate on the Wii is under 90% of
Dolphin's (Dolphin runs at full speed, so its rate is the game's own),
QUIET when the Wii's sound peaks at under a third of Dolphin's (or is
silent where Dolphin's is not), and LOCKUP when the GPU stopped. Without a
Dolphin run, only the Wii's numbers are shown.
"""
import os
import re
import statistics
import sys

WII = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(WII, "out")

RE_RETRACE = re.compile(r"n64rt: retrace (\d+)\b.*?\bswaps (\d+)")
RE_AUDIO = re.compile(r"n64rt audio: block \d+, peak (\d+)")
RE_IMGEND = re.compile(r"\bIMGEND (\d+)\s*$")


def strip(line):
    # Dolphin's log: "... OSREPORT_HLE]: 8069423c->8069421c| text".
    i = line.find("| ")
    return line[i + 2:] if "OSREPORT" in line and i >= 0 else line


def measure(path):
    """(fps, peak, lockups, seconds measured) for one run's log, or None."""
    try:
        lines = [strip(l.rstrip("\n")) for l in open(path, errors="replace")]
    except OSError:
        return None
    shots = [int(m.group(1)) for l in lines for m in [RE_IMGEND.search(l)] if m]
    if not shots:
        return None
    first, last = min(shots), max(shots)
    lockups = sum("GPU did not finish" in l for l in lines)
    rates, dumpRates, peaks = [], [], []
    prev = None          # (retrace, swaps) of the last counter line
    dumped = False       # a screenshot written since that line
    started = False      # the first screenshot is done
    for l in lines:
        if l.startswith("IMG"):
            dumped = True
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
            if started and prev and r > prev[0]:
                (dumpRates if dumped else rates).append(60.0 * (s - prev[1]) / (r - prev[0]))
            prev, dumped = (r, s), False
            continue
        m = RE_AUDIO.search(l)
        if m and started:
            peaks.append(int(m.group(1)))
    peak = max(peaks) if peaks else None
    if not rates:
        # A screenshot in every second: timed across them, shown but not judged.
        return (statistics.median(dumpRates) if dumpRates else None, peak, lockups, 0)
    return (statistics.median(rates), peak, lockups, len(rates))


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
                rows.append((game, t, "-", "-", "-", "-", "-", "no screenshots in the Wii log"))
                continue
            wf, wp, wl, wn = w
            df, dpk = (d[0], d[1]) if d else (None, None)
            speed = 100.0 * wf / df if wf and df else None
            if speed is not None and speed < 90 and wn > 0:
                flags.append("SLOW")
            if dpk and (wp is None or wp < dpk / 3):
                flags.append("QUIET")
            if wl:
                flags.append("LOCKUP x%d" % wl)
            note = "" if wn else " (timed across screenshots, not judged)"
            rows.append((game, t, fmt(wf, ".1f"), fmt(df, ".1f"), fmt(speed, ".0f") + note,
                         fmt(wp, "d"), fmt(dpk, "d"), " ".join(flags) or "ok"))
    head = ["game", "test", "fps Wii", "fps Dolphin", "speed %", "sound peak Wii",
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
