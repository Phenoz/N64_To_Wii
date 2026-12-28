#!/usr/bin/env python3
"""Check a Dolphin run log (wii/dolphin-user/run.log) for trouble that the
screenshots do not show.

Usage: logcheck.py <run.log> [program.elf]

Reports, and exits 1 if any of them occur:
  - invalid memory reads/writes. Dolphin tolerates them, but on a real Wii
    such an access is a DSI exception: a crash. With the ELF, each program
    counter is named (function, source line).
  - fatal errors from the runtime (plat_fatal), GPU lock-ups, game-logic stalls
  - Dolphin's CPU errors (unknown or invalid instructions)
  - display list commands the renderer does not implement, lists nested too deep
  - more textures in one frame than the runtime has room for
  - the PC's own graphics chip hanging during the run (black pictures)
Warnings (exit status unaffected): S2DEX commands skipped.
"""
import collections, re, subprocess, sys

if len(sys.argv) < 2:
    sys.exit(__doc__)
log = open(sys.argv[1], "rb").read().decode("latin-1").splitlines()
elf = sys.argv[2] if len(sys.argv) > 2 else None

invalid = collections.Counter()   # (kind, pc) -> count
addrs = collections.defaultdict(set)
problems, warnings = [], []
for line in log:
    m = re.search(r"Invalid (read|write) from (0x[0-9a-f]+), PC = (0x[0-9a-f]+)", line)
    if m:
        invalid[(m[1], m[3])] += 1
        if len(addrs[(m[1], m[3])]) < 3:
            addrs[(m[1], m[3])].add(m[2])
        continue
    text = line.split("| ", 1)[-1] if "OSREPORT" in line else line
    if re.search(r"unhandled display list command", text):
        problems.append(text.strip())
    # Not the port: the PC's own graphics chip hung, and every picture after
    # that is black. The test shows nothing; run it again.
    elif "VK_ERROR_DEVICE_LOST" in text:
        lost = "the PC's graphics chip hung (VK_ERROR_DEVICE_LOST): the pictures after that are black, run the test again"
        if lost not in problems:
            problems.append(lost)
    # A list that ran out of its buffer into the list that calls it: the
    # frame drawn many times over (BattleTanx with four players).
    elif re.search(r"display lists nested deeper", text):
        problems.append(text.strip())
    # What is drawn after that has no texture: white squares.
    elif re.search(r"no room for a texture", text):
        problems.append(text.strip())
    elif re.search(r"GPU did not finish|Game logic stopped|stopped responding", text):
        problems.append(text.strip())
    elif re.search(r"\bFATAL\b|exception occurred|n64rt crash: exception|too many threads|to a NULL queue|on a NULL queue|self-test FAILED", text):
        problems.append(text.strip())
    # Dolphin's own CPU errors: the program ran into something that is not
    # PowerPC code (N64 MIPS code, data). Hybrid Heaven's boot test ended
    # this way after frame 2000 and was still reported "log clean".
    elif re.search(r"Unknown instruction|Warning: Invalid instruction|JitRegCache", text):
        problems.append(text.strip())
    elif "S2DEX skipped" in text:
        m = re.search(r"(\d+) S2DEX skipped", text)
        if m and int(m[1]) > 0:
            warnings.append("S2DEX commands skipped (sprites/backgrounds not drawn)")

def where(pc):
    if not elf:
        return ""
    try:
        out = subprocess.run(["powerpc-eabi-addr2line", "-f", "-e", elf, pc], capture_output=True, text=True).stdout.split()
        return f"  {out[0]} {out[1].split('/')[-1]}" if len(out) >= 2 else ""
    except OSError:
        return ""

for (kind, pc), n in sorted(invalid.items(), key=lambda kv: -kv[1]):
    problems.append(f"invalid {kind} x{n} at PC {pc}{where(pc)} (addresses {', '.join(sorted(addrs[(kind, pc)]))})")

seen = set()
for p in problems:
    if p not in seen:
        print("PROBLEM", p)
        seen.add(p)
for w in sorted(set(warnings)):
    print("warning", w)
if not problems:
    print("log clean")
sys.exit(1 if problems else 0)
