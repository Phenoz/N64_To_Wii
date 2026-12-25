#!/usr/bin/env python3
"""Single variables passed as tables: f(&name), name a global that is no
array, f reading past its first element. On the N64 the variables declared
after it follow in memory; GCC may lay them out in any order (Goemon's
kodomoPinkAnims: a crash on entering one house).

    wii/tools/scalar_tables.py [game ...]

Prints each call with the callee's use, and whether what follows the variable
in the N64 program follows it in the Wii test build too ("in place"; look at
the MOVED ones). The cure: -fno-toplevel-reorder in the game's N64_CFLAGS.
"""
import glob
import os
import re
import subprocess
import sys

root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FUNC = re.compile(r"^[A-Za-z_][\w \t\*]*?\b(\w+)\s*\(([^;{)]*)\)\s*\{", re.M)
SCALAR = re.compile(r"^(?:extern\s+|static\s+|const\s+|volatile\s+)*(?:unsigned\s+|signed\s+)?"
                    r"([A-Za-z_]\w*)\s+(\**)\s*(\w+)\s*(?:=[^;{]*)?;", re.M)
STRUCT = re.compile(r"\}\s*(\w+)\s*;")
NAME = re.compile(r"\b(\w+)\s*\(")
BASIC = re.compile(r"^(?:[us](?:8|16|32|64)|f32|f64|int|short|char|long|float|double|Vec\w*|void)$")
SKIP = {"if", "while", "for", "switch", "return", "sizeof", "osSyncPrintf"}


def symbols(path):
    if not os.path.isfile(path):
        return {}
    out = subprocess.run(["nm", "-n", path], capture_output=True, text=True).stdout
    return {l.split()[2]: int(l.split()[0], 16) & 0xFFFFFFFF for l in out.splitlines()
            if len(l.split()) == 3 and l.split()[1] in "dDbBrRsSgGAtT"}


def layout(name, n64, order, wii):
    """Is what follows the variable on the N64 (32 bytes of it) behind it here too?"""
    at = re.match(r"D_([0-9A-Fa-f]{8})(?:_|$)", name)
    if at and wii.get(name) == int(at[1], 16):
        return "in place"
    if name not in n64 or name not in wii:
        return "not known" if name not in wii else "only in the Wii build"
    near = [o for o in order if 0 < n64[o] - n64[name] < 32]
    bad = [o for o in near if o in wii and wii[o] - wii[name] != n64[o] - n64[name]]
    if bad:
        return "MOVED: " + ", ".join(bad[:3])
    return "in place" if any(o in wii for o in near) else "nothing known behind it"


def split_args(s):
    out, d, cur = [], 0, ""
    for c in s:
        if c == "," and d == 0:
            out.append(cur)
            cur = ""
            continue
        d += (c in "([") - (c in ")]")
        cur += c
    return out + [cur]


def calls(s):
    """(function, arguments, position) of every call, nested ones too."""
    for m in NAME.finditer(s):
        if m[1] in SKIP:
            continue
        d = 0
        for j in range(m.end() - 1, min(len(s), m.end() + 1500)):
            d += (s[j] == "(") - (s[j] == ")")
            if d == 0:
                yield m[1], s[m.end():j], m.start()
                break


def body(s, i):
    d = 0
    for j in range(i, len(s)):
        if s[j] == "{":
            d += 1
        elif s[j] == "}":
            d -= 1
            if d == 0:
                return s[i:j]
    return s[i:]


for conf in sorted(glob.glob(f"{root}/wii/*/game.conf")):
    game = os.path.basename(os.path.dirname(conf))
    if sys.argv[1:] and game not in sys.argv[1:]:
        continue
    dec = next((l.split("=", 1)[1].strip() for l in open(conf) if l.startswith("decomp=")), None)
    if not dec or not os.path.isdir(f"{root}/{dec}/src"):
        continue
    text = {}
    for d, _, fs in os.walk(f"{root}/{dec}/src"):
        for f in fs:
            if f.endswith(".c"):
                s = open(os.path.join(d, f), errors="replace").read()
                s = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m[0]), s, flags=re.S)
                text[os.path.join(d, f)] = re.sub(r"//[^\n]*", "", s)
    reads = {}  # function -> {argument index: how it is read past its first element}
    for p, s in text.items():
        for m in FUNC.finditer(s):
            b = None
            for k, a in enumerate(split_args(m[2])):
                q = re.search(r"\*\s*(\w+)\s*$|(\w+)\s*\[\s*\d*\s*\]\s*$", a.strip())
                if not q:
                    continue
                n = q[1] or q[2]
                b = b if b is not None else body(s, m.end() - 1)
                u = re.search(rf"(?<![\w.>]){n}\s*\[\s*(?!0?\s*\])[^\]]+\]|(?<![\w.>])\*?{n}\+\+|\*\(\s*{n}\s*\+", b)
                if u:
                    reads.setdefault(m[1], {})[k] = u[0]
                else:
                    # kept in a structure: read from there later, unknown how
                    u = re.search(rf"(?:->|\.)\s*\w+(?:\[[^\]]*\])?\s*=\s*(?:\([^()]*\)\s*)?{n}\s*;", b)
                    if u:
                        reads.setdefault(m[1], {})[k] = "kept" + u[0]
                # passed on to another function
                for f, args, _ in calls(b):
                    if n in args:
                        for kk, aa in enumerate(split_args(args)):
                            if aa.strip() == n:
                                reads.setdefault(m[1], {}).setdefault(k, ("->", f, kk))
    def how(f, k, depth=0):
        u = reads.get(f, {}).get(k)
        if isinstance(u, tuple):
            return how(u[1], u[2], depth + 1) if depth < 4 and u[1] != f else None
        return u and f"{f}: {u}"
    val = dict(l.strip().split("=", 1) for l in open(conf) if "=" in l and not l.startswith("#"))
    n64 = symbols(f"{root}/{dec}/{val.get('n64_elf', '')}")
    wii = symbols(f"{root}/wii/{game}/{val.get('test_elf', '')}") or symbols(f"{root}/wii/{game}/{val.get('wii_elf', '')}")
    # only data counts as a neighbour (overlays share addresses with other code);
    # the Wii build tells: the N64 one has some overlays' data in a code section
    data = {l.split()[2] for f in ("test_elf", "wii_elf") if os.path.isfile(f"{root}/wii/{game}/{val.get(f, '')}")
            for l in subprocess.run(["nm", f"{root}/wii/{game}/{val[f]}"], capture_output=True, text=True).stdout.splitlines()
            if len(l.split()) == 3 and l.split()[1] in "dDbBrRsSgG"}
    order = sorted((o for o in n64 if o in data), key=n64.get)
    found = []
    funcs = {m[1] for s in text.values() for m in FUNC.finditer(s)}
    for p, s in text.items():
        scalars = {m[3]: m[1] + m[2] for m in SCALAR.finditer(s) if m[2] or BASIC.match(m[1])}
        for f, args, at in calls(s):
            if "&" not in args:
                continue
            for k, a in enumerate(split_args(args)):
                m = re.match(r"^\s*(?:\([^()]*\)\s*)?&\s*(\w+)\s*$", a)
                if m and m[1] in scalars:
                    u = how(f, k)
                    if u and m[1] not in funcs:
                        line = s.count("\n", 0, at) + 1
                        found.append(f"  {os.path.relpath(p, root + '/' + dec)}:{line}: {f}(&{m[1]}), {scalars[m[1]]}; {u}; {layout(m[1], n64, order, wii)}")
    print(f"{game}: {len(found)}")
    for l in sorted(set(found)):
        print(l[:260])
