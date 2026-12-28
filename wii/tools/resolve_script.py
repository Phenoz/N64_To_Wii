#!/usr/bin/env python3
"""Give a test script's named addresses the port's numbers, for a run on the
Wii (hw-test.sh, wii-sweep.sh): "poke"/"pokeb"/"peek"/"pokeif" lines may name a variable
(<symbol>[+<offset>]) and "clockstep" and "sync" may too; run-tests.sh resolves them
per side the same way.

    resolve_script.py <script.txt> <test.elf>   (prints the script)

N64RT_FF=1 in the environment adds a "fastforward" line, as run-tests.sh
does (tools/ff_frame.awk; not for a game.conf with fastforward=no, drawing
for one with fastforward=draw).
"""
import os
import re
import subprocess
import sys

script, elf = sys.argv[1], sys.argv[2]
addr = {}
for line in subprocess.run(["powerpc-eabi-nm", elf], capture_output=True, text=True, check=True).stdout.splitlines():
    p = line.split()
    if len(p) == 3:
        addr.setdefault(p[2], int(p[0], 16))


def resolve(ref, line):
    sym, _, off = ref.partition("+")
    if sym not in addr:
        sys.exit(f"resolve_script: no address for {sym} ({line.strip()})")
    return "%08x" % (addr[sym] + (int(off, 0) if off else 0))


for line in open(script):
    p = line.split()
    if len(p) >= 4 and p[0] in ("poke", "pokeb", "pokep", "peek") and not re.fullmatch(r"[0-9a-fA-F]+", p[2]):
        p[2] = resolve(p[2], line)
        line = " ".join(p) + "\n"
    if len(p) >= 4 and p[0] in ("poke", "pokep") and p[-1].startswith("&"):
        p[-1] = resolve(p[-1][1:], line)
        line = " ".join(p) + "\n"
    elif len(p) == 7 and p[0] == "pokeif":
        for k in (2, 5):
            if not re.fullmatch(r"[0-9a-fA-F]+", p[k]):
                p[k] = resolve(p[k], line)
        line = " ".join(p) + "\n"
    elif len(p) == 2 and p[0] == "clockstep" and not re.fullmatch(r"[0-9a-fA-F]+", p[1]):
        line = "clockstep %s\n" % resolve(p[1], line)
    elif len(p) >= 3 and p[0] == "sync" and not re.fullmatch(r"[0-9a-fA-F]+", p[2]):
        line = " ".join(["sync", p[1], resolve(p[2], line)] + p[3:]) + "\n"
    elif len(p) >= 2 and p[0] == "pak" and p[1] == "from":
        # On the Wii the tests of a game share one pak file: the test named
        # must run just before this one (hw-batch.sh runs them in order).
        line = "pak keep\n"
    sys.stdout.write(line)


def fast_forward_conf():
    """The game.conf (wii/<game>/, where the test program is: a script may be a
    variant in wii/out/variants/) "fastforward=" value: no
    (never), draw (draws meanwhile: a game that sets state once in a list
    that would be skipped), or empty."""
    conf = os.path.join(os.path.dirname(os.path.abspath(elf)), "game.conf")
    try:
        for l in open(conf):
            if l.strip().startswith("fastforward="):
                return l.strip().split("=", 1)[1]
    except OSError:
        pass
    return ""


if os.environ.get("N64RT_FF", "0") == "1" and fast_forward_conf() != "no":
    here = os.path.dirname(os.path.abspath(__file__))
    end = subprocess.run(["awk", "-v", "m=" + os.environ.get("FF_MARGIN", "60"), "-f",
                          os.path.join(here, "ff_frame.awk"), script],
                         capture_output=True, text=True, check=True).stdout.strip()
    if end:
        sys.stdout.write("fastforward %s%s\n" % (end, " draw" if os.environ.get("FF_DRAW") == "1" or fast_forward_conf() == "draw" else ""))
