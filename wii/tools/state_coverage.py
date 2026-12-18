#!/usr/bin/env python3
"""Which of a game's states the tests have reached, and which none has.

A game's states are the values of a few variables the decomp declares with
an enum: which screen it is on, which game mode, ... `game.conf` names them,
one line each:

    state=<symbol> <size 1|2|4> <header, from the decomp root> <enum name>

e.g.  state=main_no 4 include/main.h enum_main_no
      state=D_80362698+0xE 2 src/app/task.h VehicleId   (a struct field)

run-tests.sh has the port's test build watch those variables (it logs
"STATE <symbol> <value>" whenever one changes); this script reads the logs of
every test in wii/out/<game>/ and lists, per variable, the enum's values with
the tests that reached each. A value no test reached is a workflow without a
test: the list is the test plan's to-do list.

Usage: state_coverage.py <game>          (prints Markdown)
"""
import glob
import os
import re
import sys

here = os.path.dirname(os.path.abspath(__file__))
wii = os.path.dirname(here)
root = os.path.dirname(wii)
game = sys.argv[1]
conf = {}
states = []
for line in open(os.path.join(wii, game, "game.conf")):
    line = line.strip()
    if line.startswith("#") or "=" not in line:
        continue
    k, v = line.split("=", 1)
    if k == "state":
        states.append(v.split())
    else:
        conf[k] = v
decomp = os.path.join(root, conf["decomp"])


def enum_values(header, name):
    """{value: name} of `typedef enum <name> { ... }` (or `enum <name> {`)."""
    text = open(os.path.join(decomp, header), encoding="utf-8", errors="replace").read()
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    m = re.search(r"enum\s+" + re.escape(name) + r"\s*\{(.*?)\}", text, re.S)
    if not m:
        m = re.search(r"enum\s*\{(.*?)\}\s*" + re.escape(name) + r"\s*;", text, re.S)
    if not m:
        sys.exit(f"state_coverage: no enum {name} in {header}")
    values, nxt = {}, 0
    for item in m.group(1).split(","):
        item = re.sub(r"#.*", "", item).strip()
        if not item:
            continue
        if "=" in item:
            n, v = (x.strip() for x in item.split("=", 1))
            try:
                nxt = int(v, 0)
            except ValueError:
                # a value given by another enumerator or an expression: skip
                continue
        else:
            n = item
        if not re.search(r"_(MAX|NUM|COUNT|END)$", n):  # a count, not a state
            values[nxt] = n
        nxt += 1
    return values


seen = {}  # symbol -> value -> set of tests
for log in sorted(glob.glob(os.path.join(wii, "out", game, "*", "port", "run.log"))):
    test = log.split(os.sep)[-3]
    for line in open(log, errors="replace"):
        m = re.search(r"STATE (\S+) (-?\d+)", line)
        if m:
            seen.setdefault(m.group(1), {}).setdefault(int(m.group(2)), set()).add(test)

print(f"## State coverage\n")
print("Values of the game's state variables (game.conf `state=`) that the tests reached. "
      "A value no test reached is a workflow without a test.\n")
total = reached = 0
for symbol, size, header, enum in states:
    vals = enum_values(header, enum)
    got = seen.get(symbol, {})
    print(f"### `{symbol}` ({enum})\n")
    print("| value | name | reached by |")
    print("|---|---|---|")
    for v in sorted(vals):
        tests = sorted(got.get(v, ()))
        total += 1
        reached += bool(tests)
        shown = ", ".join(tests[:4]) + (f" (+{len(tests) - 4})" if len(tests) > 4 else "")
        print(f"| {v} | {vals[v]} | {shown if tests else '**not reached**'} |")
    extra = sorted(set(got) - set(vals))
    if extra:
        print(f"\nValues outside the enum: {', '.join(map(str, extra))}")
    print()
print(f"{reached} of {total} state values reached.")
