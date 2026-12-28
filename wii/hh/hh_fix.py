#!/usr/bin/env python3
"""Source fixes for GCC that every Hybrid Heaven file may need, before the
shared rewrites (../tools/unpin.py, cast_calls.py, sp_frame.py).

- `0xEFE-0xEF2`: one preprocessing number to a C99 preprocessor (an E
  followed by a sign is an exponent); IDO's read two numbers. A space goes
  before the sign.
- Calls with more or fewer arguments than the prototype in force: IDO
  warned, GCC 14 stops. The decomp declares each callee in each function's
  block, sometimes with a different count than a call has (`winSet`, a
  format and its values). Such a call goes through an unprototyped cast,
  which passes what it is given, as the MIPS call did; on the PowerPC a
  float then arrives as a double in the same float register, which a float
  parameter reads the same.

- A function's name declared as data and used with an offset
  (`extern u8 obj049WaitCueCamLine208[]; ... obj049WaitCueCamLine208 + 0xDC`):
  the decomp's way to write an address of whatever overlay is loaded there
  (here enemy data of file 12), named after a function another overlay has
  nearby. The Wii has that function elsewhere, and the offset led into its
  code: the N64 address itself.

- One variable declared under two or three names (`extern s16 D_80164E20;
  extern s16 B_80164E20; extern s16 func_80164E20;`), which made IDO read it
  again: GCC takes them for different variables, and may move a read of one
  before a write of the other. Same type: one name.

Usage: hh_fix.py <in.c> <out.c> <readelf -s of the decomp's ELF> [<argfix.txt>]
"""
import glob
import os
import os
import re
import sys

src, dst, syms = sys.argv[1:4]
# Another game's argfix.txt (its own build uses this script too).
argfix = sys.argv[4] if len(sys.argv) > 4 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "argfix.txt")
text = open(src, encoding="utf-8", errors="surrogateescape").read()

text = re.sub(r"\b(0[xX][0-9A-Fa-f]*[eE])([+-])(?=\s*(?:0[xX])?[0-9])", r"\1 \2", text)

KEYWORDS = {"if", "while", "for", "switch", "return", "sizeof", "else", "do", "case", "goto"}


def find_close(t, i):
    """Index of the ')' closing the '(' before t[i]."""
    depth = 1
    while i < len(t):
        c = t[i]
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return i
        elif c in "\"'":
            q = c
            i += 1
            while i < len(t) and t[i] != q:
                i += 2 if t[i] == "\\" else 1
        i += 1
    return -1


# Calls that pass fewer arguments than the function takes, where the
# original's registers still held the missing ones (argfix.txt, made with
# wii/tools/argregs.py): the PowerPC registers hold something else there,
# so the arguments are passed as written in that file. Applied before
# anything here changes line numbers.
def apply_argfix():
    global text
    rel = src[src.index("/src/") + 1:] if "/src/" in src else src
    fixes = []
    for l in open(argfix):
        m = re.match(r"(\S+):(\d+)\s+(\w+(?:\(\))?|\(\*\w+\)):\s*(.*?)\s*(?:#.*)?$", l)
        if m and m[1] == rel:
            fixes.append((int(m[2]), m[3], m[4]))
    if not fixes:
        return
    lines = text.split("\n")
    for n, name, args in fixes:
        l = lines[n - 1]
        if name.endswith("()"):  # `f(): params`: the definition's parameter list
            name = name[:-2]
            args = "=" + args
        find = r"(?<![\w.>])" + name + r"\s*\("
        if name.startswith("("):  # `(*f): params`: a pointer's declaration
            find = re.escape(name) + r"\s*\("
            args = "=" + args
        m = re.search(find, l)
        if not m:
            sys.exit(f"argfix.txt: no call to {name} on {rel}:{n}")
        close = find_close(l, m.end())
        if close < 0:
            sys.exit(f"argfix.txt: the call to {name} on {rel}:{n} does not end on that line")
        if args.startswith("="):  # `f:= a, b`: the whole argument list
            lines[n - 1] = l[:m.end()] + args[1:].strip() + l[close:]
        else:
            sep = ", " if l[m.end():close].strip() else ""
            lines[n - 1] = l[:close] + sep + args + l[close:]
    text = "\n".join(lines)


def count_args(s):
    s = s.strip()
    if not s or s == "void":
        return 0
    depth, n = 0, 1
    i = 0
    while i < len(s):
        c = s[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        elif c == "," and depth == 0:
            n += 1
        elif c in "\"'":
            q = c
            i += 1
            while i < len(s) and s[i] != q:
                i += 2 if s[i] == "\\" else 1
        i += 1
    return n


apply_argfix()


# The decomp's per-function renames, `#define f f__caller` ... `#undef f`:
# a name means what the latest of these before it makes it mean.
import bisect
renames = {}
for m in re.finditer(r"(?m)^[ \t]*#[ \t]*(define|undef)[ \t]+([A-Za-z_]\w*)(?:[ \t]+([A-Za-z_]\w*)[ \t]*$)?", text):
    renames.setdefault(m[2], []).append((m.start(), m[3] if m[1] == "define" else None))


def eff(name, pos):
    lst = renames.get(name)
    if not lst:
        return name
    i = bisect.bisect_left([p for p, _ in lst], pos) - 1
    return name if i < 0 or lst[i][1] is None else lst[i][1]


# K&R definitions (`void f(a, b)\nu16 a; ...\n{`) with a prototype in the
# file whose parameters are narrower than int, or differ: GCC calls the two
# conflicting; IDO did not. The definition takes its parameters as the
# prototype has them and converts each to its K&R type, as the K&R
# definition did. Without a prototype it stays K&R.
TYPEWORDS = {"void", "char", "short", "int", "long", "float", "double", "unsigned", "signed", "s8", "u8", "s16",
             "u16", "s32", "u32", "s64", "u64", "f32", "f64", "size_t"}


def param_type(p):
    """The type of a prototype's parameter, without its name."""
    p = " ".join(p.split())
    m = re.match(r"^(.*?[\s\*])([A-Za-z_]\w*)$", p)
    if m and m[1].strip() and m[1].split()[-1] not in ("struct", "union", "enum") and m[2] not in TYPEWORDS:
        return m[1].strip()
    return p


def is_type(p):
    p = " ".join(p.split())
    w = re.findall(r"[A-Za-z_]\w*", p)
    return bool(w) and (len(w) > 1 or "*" in p or w[0] in TYPEWORDS or not w[0].islower() or "_" in w[0][1:])


def kr(m):
    names = [n.strip() for n in m[3].split(",") if n.strip()]
    types = {}
    for d in m[4].split(";"):
        d = " ".join(d.split())
        if not d:
            continue
        dm = re.match(r"((?:(?:const|unsigned|signed|struct|union|enum)\s+)*[A-Za-z_]\w*)\s*(.*)$", d)
        if not dm:
            return m[0]
        base, decls = dm[1], dm[2]
        for one in decls.split(","):
            one = one.strip()
            nm = re.search(r"([A-Za-z_]\w*)", one)
            if not nm:
                return m[0]
            types[nm[1]] = (base, one)
    params = []
    for n in names:
        if n in types:
            params.append(f"{types[n][0]} {types[n][1]}")
        else:
            params.append(f"int {n}")
    # A prototype in the file with as many parameters: the definition takes
    # them as declared there (GCC wants the two to agree) and converts each
    # to its K&R type at the start, as the K&R definition did.
    key = eff(m[2], m.start())
    proto = None
    for pm in re.finditer(r"(?m)^[ \t]*(?:extern[ \t]+)?(?!return\b)[A-Za-z_][\w \t]*[ \t\*]+([A-Za-z_]\w*)[ \t]*\(([^()]*)\)[ \t]*;", text):
        if eff(pm[1], pm.start()) == key and pm[2].strip() and pm[2].strip() != "void" and "..." not in pm[2]:
            ps = [x.strip() for x in pm[2].split(",")]
            if all(is_type(x) for x in ps):
                proto = ps
    if proto is None or len(proto) != len(names) or any(re.search(r"[\[\]]", types.get(n, ("", ""))[1]) for n in names):
        return m[0]  # no prototype to agree with: GCC takes K&R as it is
    head, conv = [], []
    for i, n in enumerate(names):
        head.append(f"{param_type(proto[i])} hh_kr{i}")
        conv.append(f"{params[i]} = ({params[i].rsplit(n, 1)[0].strip()})hh_kr{i};")
    return f"{m[1]}{m[2]}({', '.join(head)})\n{{ " + " ".join(conv)
text = re.sub(r"(?m)^([A-Za-z_][\w \t\*]*?[ \t\*])([A-Za-z_]\w*)\(([A-Za-z_][\w \t,]*)\)[ \t]*\n((?:[ \t]*[A-Za-z_][^{}()\n]*;[ \t]*\n)+)\{", kr, text)


# The renames again, on the text as it now is.
renames = {}
for m in re.finditer(r"(?m)^[ \t]*#[ \t]*(define|undef)[ \t]+([A-Za-z_]\w*)(?:[ \t]+([A-Za-z_]\w*)[ \t]*$)?", text):
    renames.setdefault(m[2], []).append((m.start(), m[3] if m[1] == "define" else None))

# Prototypes and definitions: (position, name, return type, parameter count
# or None when unprototyped or variadic). The decomp's headers' come first
# (position -1): every file includes them through common.h.
protos = {}
HEADERS = os.path.join(os.path.dirname(os.path.abspath(src)).split("/src/")[0], "include")
decl = re.compile(r"(?m)^[ \t]*(?:extern\s+|static\s+)?((?:const\s+|unsigned\s+|signed\s+|struct\s+)?[A-Za-z_]\w*[\s\*]+?)"
                  r"(\**)\s*([A-Za-z_]\w*)\s*\(")
for m in decl.finditer(text):
    ret, stars, name = m[1].strip(), m[2], m[3]
    if ret in KEYWORDS or ret.split()[-1] in KEYWORDS or name in KEYWORDS:
        continue
    close = find_close(text, m.end())
    if close < 0:
        continue
    after = text[close + 1:].lstrip()[:1]
    if after not in (";", "{"):
        continue
    params = text[m.end():close].strip()
    n = None if params == "" or "..." in params else count_args(params)
    protos.setdefault(eff(name, m.start()), []).append((m.start(), ret + (" " + stars if stars else ""), n, close))

for h in sorted(glob.glob(os.path.join(HEADERS, "*.h"))):
    ht = open(h, encoding="utf-8", errors="surrogateescape").read()
    for m in decl.finditer(ht):
        ret, stars, name = m[1].strip(), m[2], m[3]
        if ret in KEYWORDS or ret.split()[-1] in KEYWORDS or name in KEYWORDS:
            continue
        close = find_close(ht, m.end())
        if close < 0 or ht[close + 1:].lstrip()[:1] != ";":
            continue
        params = ht[m.end():close].strip()
        n = None if params == "" or "..." in params else count_args(params)
        protos.setdefault(name, []).insert(0, (-1, ret + (" " + stars if stars else ""), n, -1))

out, pos, changed = [], 0, 0
call = re.compile(r"(?<![\w.>])([A-Za-z_]\w*)\s*\(")
for m in call.finditer(text):
    name = m[1]
    key = eff(name, m.start())
    if key not in protos or m.start() < pos:
        continue
    # The latest declaration with parameters: a later `extern void f();`
    # keeps the prototype in force (C's composite type).
    before = [p for p in protos[key] if p[0] < m.start() and p[2] is not None]
    if not before:
        continue
    start, ret, n, pclose = before[-1]
    # A declaration or definition line itself.
    line = text[text.rfind("\n", 0, m.start()) + 1:m.start()]
    if re.match(r"\s*extern\b", line) and "=" not in line:
        continue  # `extern s32 a(), b();`
    if re.match(r"\s*#", line):
        continue  # `#define f(a, b) f()`: the decomp's argument-dropping macros
    if re.search(r"[\w\*]\s*$", line) and not re.search(r"(return|else|=|\(|,|!|&&|\|\||\?|:)\s*$", line):
        continue
    close = find_close(text, m.end())
    if close < 0:
        continue
    if count_args(text[m.end():close]) == n:
        continue
    out.append(text[pos:m.start()])
    out.append(f"(({ret} (*)()){name})(")
    pos = m.end()
    changed += 1
out.append(text[pos:])
text = "".join(out)

# `extern struct S v[];` before struct S is complete (the decomp completes
# renamed copies, `#define S S__caller`, or S further down): GCC refuses an
# array of an incomplete type, IDO did not. Until then such an array can
# only be used as an address. Declared after the struct's definition where
# there is one further down, else as bytes.
struct_defs = {}
for m in re.finditer(r"\bstruct[ \t]+([A-Za-z_]\w*)[ \t\n]*\{", text):
    struct_defs.setdefault(eff(m[1], m.start()), m.start())
for h in sorted(glob.glob(os.path.join(HEADERS, "*.h"))):
    for m in re.finditer(r"\bstruct[ \t]+([A-Za-z_]\w*)[ \t\n]*\{", open(h, errors="replace").read()):
        struct_defs[m[1]] = -1
moved = []  # edits: (start, end, replacement), on the text as it is here
def struct_end(pos):
    i = text.index("{", pos)
    depth = 0
    while i < len(text):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text.index(";", i) + 1
        i += 1
    return len(text)
def incomplete_array(m):
    key = eff(m[1], m.start())
    at = struct_defs.get(key, len(text))
    if at < m.start():
        return m[0]
    if at < len(text):
        # completed further down: declared right after the definition
        # Until the definition the name is bytes at the same symbol (an
        # assembler label), after it the array of the complete struct.
        e = struct_end(at)
        v = eff(m[2], m.start())
        moved.append((e, e, f"\n#undef {v}\nextern struct {key} {v}[]; /* here: struct complete */"))
        return f'extern u8 hh_inc_{v}[] __asm__("{v}"); /* struct {m[1]}: complete below */\n#define {v} hh_inc_{v}'

    return f"{m[0][:len(m[0]) - len(m[0].lstrip())]}extern u8 {m[2]}[]; /* struct {m[1]}: never complete */"
for m in re.finditer(r"(?m)^[ \t]*extern[ \t]+struct[ \t]+([A-Za-z_]\w*)[ \t]+([A-Za-z_]\w*)[ \t]*\[[ \t]*\][ \t]*;", text):
    r = incomplete_array(m)
    if r != m[0]:
        moved.append((m.start(), m.end(), r))
for a, b, r in sorted(moved, reverse=True):
    text = text[:a] + r + text[b:]

# Functions declared only inside a function body (`    extern s32 f();`)
# and called from others too: IDO declared them implicitly there; the
# rewritten calls (cast_calls.py) need a declaration in scope. Declared at
# file scope as well, under the name the block's renames give them.
BASIC = r"(?:void|s8|u8|s16|u16|s32|u32|s64|u64|f32|f64|int|char|short|long|float|double|unsigned|signed)"
hoist = []
for m in re.finditer(r"(?m)^[ \t]+extern[ \t]+(" + BASIC + r"(?:[ \t]+" + BASIC + r")*[ \t\*]*?)[ \t]*(\**)[ \t]*([A-Za-z_]\w*)[ \t]*\([ \t]*\)[ \t]*;", text):
    line = f"extern {m[1].strip()} {m[2]}{eff(m[3], m.start())}();"
    if line not in hoist:
        hoist.append(line)
if hoist:
    inc = list(re.finditer(r"(?m)^[ \t]*#[ \t]*include[^\n]*\n", text))
    at = inc[-1].end() if inc else 0
    text = text[:at] + "\n".join(hoist) + "\n" + text[at:]

as_data = {m[1] for m in re.finditer(r"(?m)^[ \t]*extern[ \t]+(?:const[ \t]+)?[us]8[ \t]+([A-Za-z_]\w*)[ \t]*\[[ \t]*\][ \t]*;", text)}
as_data = {n for n in as_data if re.search(r"(?<![\w.>&])" + n + r"[ \t]*\+[ \t]*(?:0[xX][0-9A-Fa-f]+|[0-9]+)\b", text)}
if as_data:
    func = {}
    for l in open(syms):
        q = l.split()
        if len(q) >= 8 and q[3] == "FUNC" and q[7] in as_data:
            func[q[7]] = int(q[1], 16)
    for n, a in sorted(func.items()):
        def at(m):
            return f"((u8 *)0x{a + int(m[1], 0):08X} /* {n} + {m[1]} */)"
        text, k = re.subn(r"(?<![\w.>&])" + n + r"[ \t]*\+[ \t]*(0[xX][0-9A-Fa-f]+|[0-9]+)\b", at, text)
        sys.stderr.write(f"hh_fix: {src}: {k} addresses given as {n} + an offset\n")
# One variable under several names. The decomp renames each function's externs
# (`#define B_80164E20 B_80164E20__camAvoidWallsRotate`), so the name to change
# is the one the declaration ends up with.
macro, decls = {}, {}
for line in text.split("\n"):
    m = re.match(r"#\s*define\s+(\w+)\s+(\w+)\s*$", line)
    if m:
        macro[m[1]] = m[2]
        continue
    m = re.match(r"#\s*undef\s+(\w+)", line)
    if m:
        macro.pop(m[1], None)
        continue
    m = re.match(r"\s*extern\s+([\w ]+?[\s*]+)((?:[A-Za-z]+_)(80[0-9A-F]{6}))\b\s*((?:\[[^\]]*\])*)\s*;", line)
    if m:
        real = macro.get(m[2], m[2])
        if real.startswith(m[2]):
            decls.setdefault((m[3], real[len(m[2]):]), {}).setdefault(real, set()).add(" ".join(m[1].split()) + m[4])
for names in decls.values():
    if len(names) > 1 and len(set().union(*names.values())) == 1:
        first = min(names, key=lambda n: (not n.startswith("D_"), n))
        for n in names:
            if n != first:
                text = re.sub(r"\b" + n + r"\b", first, text)

open(dst, "w", encoding="utf-8", errors="surrogateescape").write(text)
if changed:
    sys.stderr.write(f"hh_fix: {src}: {changed} calls with another argument count than their prototype\n")
