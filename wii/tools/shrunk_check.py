#!/usr/bin/env python3
"""Functions that came out of the Wii build much smaller than they are in the
N64 one: GCC may have worked out that code "cannot" run, or a result from what
C leaves undefined, and thrown the rest away. Harvest Moon 64's storeTool was
two instructions, "return 1" (its loop counts one past the array: see
loop-option in static_checks.py); seven of Hybrid Heaven's motionModel
functions were "return 0" (called without the model they take).

Usage: shrunk_check.py <game> [game ...]     (N=<lines>, 25 by default)
Needs the test build (`make -C wii/<game> SHOTS=1`), the decomp's ELF and
`source toolchain/env.sh`. Lists the functions smaller than 45% of the
original that call nothing else (one whose work went to another function, by
inlining the other way round, is no news), the smallest first, with their
first instructions. Most lines are harmless: empty functions the port
replaces, loops the original unrolled, a function that is another's wrapper.
Read those that do something in the source.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MIPS_NM = os.path.join(ROOT, "toolchain/mips/usr/bin/mips-linux-gnu-nm")
SMALL = 0.45


def out(*cmd):
    return subprocess.run(cmd, capture_output=True, text=True).stdout


def read_conf(game):
    conf = {}
    for line in open(os.path.join(ROOT, "wii", game, "game.conf")):
        m = re.match(r"(\w+)=(.*)", line)
        if m:
            conf[m[1]] = m[2].strip()
    return conf


def functions(nm, elf):
    """name -> size, without the names that occur twice (static functions)."""
    syms, twice, sizes = [], set(), {}
    for line in out(nm, "-n", "-S", elf).split("\n"):
        w = line.split()
        if len(w) == 4 and w[2] in "tTwW":
            syms.append((int(w[0], 16), int(w[1], 16), w[3]))
        elif len(w) == 3 and w[1] in "tTwW":
            syms.append((int(w[0], 16), 0, w[2]))
    at = sorted({s[0] for s in syms})
    room = {a: b - a for a, b in zip(at, at[1:])}
    for addr, size, name in syms:
        if name in sizes:
            twice.add(name)
        sizes[name] = size or room.get(addr, 0)
    return {n: s for n, s in sizes.items() if n not in twice}


def code(elf):
    """name -> its instructions."""
    funcs, cur = {}, None
    for line in out("powerpc-eabi-objdump", "-d", "--no-show-raw-insn", elf).split("\n"):
        m = re.match(r"[0-9a-f]+ <(.*)>:$", line)
        if m:
            cur = funcs.setdefault(m[1], [])
        elif cur is not None and ":\t" in line:
            cur.append(line.split(":\t", 1)[1].replace("\t", " "))
    return funcs


def calls_others(name, body):
    for ins in body:
        if re.match(r"b\w*ctrl?\b|b\w+lrl\b", ins):
            return True
        m = re.match(r"b\w*[+-]? .*<([^>+]*)(?:\+0x[0-9a-f]+)?>$", ins)
        if m and m[1] != name:
            return True
    return False


for game in sys.argv[1:]:
    conf = read_conf(game)
    n64 = os.path.join(ROOT, conf["decomp"], conf.get("n64_elf", ""))
    wii = os.path.join(ROOT, "wii", game, conf["test_elf"])
    if not os.path.isfile(n64) or not os.path.isfile(wii):
        print(f"{game}: not checked, no {n64 if not os.path.isfile(n64) else wii}")
        continue
    before, after = functions(MIPS_NM, n64), functions("powerpc-eabi-nm", wii)
    # (libultra's and libaudio's names are the runtime's own functions here)
    both = [n for n in before if n in after and not re.match(r"_*(os|n_al|al)[A-Z]", n)]
    small = [n for n in both if 0x40 <= before[n] < 0x20000 and 0 < after[n] < before[n] * SMALL]
    body = code(wii) if small else {}
    small = [n for n in small if not calls_others(n, body.get(n, []))]
    print(f"{game}: {len(both)} functions in both builds, {len(small)} much smaller on the Wii")
    for n in sorted(small, key=lambda n: after[n] / before[n])[:int(os.environ.get("N", "25"))]:
        print(f"  {n}: {before[n]:#x} -> {after[n]:#x}: {' ; '.join(body.get(n, [])[:6])}")
