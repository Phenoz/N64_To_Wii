#!/usr/bin/env python3
"""Give a test script's named addresses the port's numbers, for a run on the
Wii (hw-test.sh, wii-sweep.sh): "poke"/"pokeb" lines may name a variable
(<symbol>[+<offset>]) and "clockstep" may too; run-tests.sh resolves them
per side the same way.

    resolve_script.py <script.txt> <test.elf>   (prints the script)

N64RT_FF=1 in the environment adds a "fastforward" line, as run-tests.sh
does (tools/ff_frame.awk; not for a game.conf with fastforward=no).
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
    if len(p) >= 4 and p[0] in ("poke", "pokeb") and not re.fullmatch(r"[0-9a-fA-F]+", p[2]):
        p[2] = resolve(p[2], line)
        line = " ".join(p) + "\n"
    elif len(p) == 2 and p[0] == "clockstep" and not re.fullmatch(r"[0-9a-fA-F]+", p[1]):
        line = "clockstep %s\n" % resolve(p[1], line)
    sys.stdout.write(line)


def fast_forward_allowed():
    """Not for a game whose game.conf (wii/<game>/, above tests/) says
    fastforward=no."""
    conf = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(script))), "game.conf")
    try:
        return "fastforward=no" not in [l.strip() for l in open(conf)]
    except OSError:
        return True


if os.environ.get("N64RT_FF", "0") == "1" and fast_forward_allowed():
    here = os.path.dirname(os.path.abspath(__file__))
    end = subprocess.run(["awk", "-v", "m=" + os.environ.get("FF_MARGIN", "60"), "-f",
                          os.path.join(here, "ff_frame.awk"), script],
                         capture_output=True, text=True, check=True).stdout.strip()
    if end:
        sys.stdout.write("fastforward %s%s\n" % (end, " draw" if os.environ.get("FF_DRAW") == "1" else ""))
