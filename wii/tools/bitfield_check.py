#!/usr/bin/env python3
"""Sums with an unsigned bit-field that can go below zero (IDO games).

    source toolchain/env.sh
    wii/tools/bitfield_check.py <game> [game ...]     (1-4 minutes a game)

IDO takes an unsigned bit-field (`u32 alpha : 8;`) for an unsigned number in a
sum; GCC, as the C standard has it, for a signed one, since all its values fit
an int. The bits of a sum are the same either way, but not what is done with
one below zero: with alpha = 5, `alpha - 10 < 0` is false on the N64 and true
here, `(alpha - 10) / 2` is 0x7FFFFFFD there and -2 here, `(f32)(alpha - 10)`
is 4294967291.0 there and -5.0 here. Games built with KMC or SN GCC behave as
on the Wii.

The game is compiled once more, in a folder of its own that is deleted
afterwards, with GCC writing down every expression (-fdump-tree-original), and
each comparison, division, shift to the right or conversion to a float that
such a sum goes into is listed:

  minus  a subtraction or a negative constant takes part
  var    a signed variable takes part, which may never be negative

A cast to a signed type written in the source looks the same in the dump: such
a place is right as it is. Fix a place where the number does go below zero with
a cast to u32 under TARGET_WII. KEEP=<folder> keeps what GCC wrote there and
uses it the next time.
"""
import collections
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(os.path.dirname(here))

WRAPPER = r"""#!/usr/bin/env bash
compile=0 o= p=
for x in "$@"; do [ "$x" = -c ] && compile=1; [ "$p" = -o ] && o="$x"; p="$x"; done
case "$compile$o" in
  1*build/bitfields/game/*) n="${o##*build/bitfields/game/}"
    exec REAL "$@" -O0 -fdump-tree-original="TMP/d/${n//\//,}" ;;
esac
exec REAL "$@"
"""

UNS = r"(?:u8|u16|u32|vu8|vu16|vu32|uint8_t|uint16_t|uint32_t|uint|uchar|ushort|unsigned(?:\s+(?:int|char|short|long))?)"
SIGNED = {"s32", "int", "signed int", "long int", "s16", "short int", "s8", "signed char", "bool32", "BOOL"}
FLOAT = {"f32", "float", "f64", "double"}


def bitfield_names(decomp):
    names = set()
    for top in ("include", "src", "lib", "ultralib/include", "matching/include", "matching/src"):
        for d, _, fs in os.walk(f"{decomp}/{top}"):
            for f in fs:
                if not f.endswith((".h", ".c", ".inc")):
                    continue
                try:
                    s = open(os.path.join(d, f), errors="replace").read()
                except OSError:
                    continue
                s = re.sub(r"/\*.*?\*/|//[^\n]*", " ", s, flags=re.S)
                for m in re.finditer(r"\b" + UNS + r"\s+((?:\w+\s*:\s*\w+\s*,?\s*)+);", s):
                    for n, w in re.findall(r"(\w+)\s*:\s*(\w+)", m[1]):
                        if w not in ("32", "0x20"):
                            names.add(n)
    return names


TOK = re.compile(r"\s*(?:(\"(?:\\.|[^\"\\])*\")|('(?:\\.|[^'\\])+')|((?:\d+\.\d*|\.\d+|\d+)(?:[eE][-+]?\d+)?\w*)|([A-Za-z_$][\w$.]*(?<!\.))|"
                 r"(->|<<=|>>=|<<|>>|<=|>=|==|!=|&&|\|\||\+\+|--|[-+*/%&|^]=|.))")
PREC = {"*": 10, "/": 10, "%": 10, "+": 9, "-": 9, "<<": 8, ">>": 8, "<": 7, ">": 7, "<=": 7, ">=": 7, "==": 6,
        "!=": 6, "&": 5, "^": 4, "|": 3, "&&": 2, "||": 1}
TYPEWORD = re.compile(r"^(?:const|volatile|struct|union|enum|unsigned|signed|int|char|short|long|float|double|void|"
                      r"[a-z]+\d+|\w+)$")


def simple(line):
    """A line of the dump as a bare expression: no declaration, no labels, no
    casts to function pointers."""
    s = line.strip().rstrip(";")
    s = re.sub(r"\bgoto <D\.\d+>.*$", "", s)
    s = re.sub(r"^(?:if|while|switch|return|goto|else)\b", "", s).strip()
    s = re.sub(r"/\[(?:ex|fl|cl|rd)\]", "/", s)
    s = re.sub(r"<unnamed-unsigned:\d+>", "u32", s)
    s = re.sub(r"<unnamed-signed:\d+>", "s32", s)
    for _ in range(3):
        s = re.sub(r"\((?:const |volatile )*(?:(?:struct|union|enum|unsigned|long) )*[\w.]+[ *]*"
                   r"\(\*+(?:const )?(?:<\w+>|\w*)\)\s*\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\)\)", "", s)
    s = re.sub(r"^(?:static |const |volatile |register )*(?:(?:struct|union|enum|unsigned|signed|long|short) )*[A-Za-z_]\w*"
               r"[ *]+(?:const )?([A-Za-z_]\w*(?:\[\d+\])* = )", r"\1", s)
    return s


class Bad(Exception):
    pass


class Node:
    __slots__ = ("bf", "neg", "a", "b", "last")

    def __init__(self, a, b, bf=False, neg=1, last=None):
        self.a, self.b, self.bf, self.neg, self.last = a, b, bf, neg, last


class Parser:
    """The expressions of -fdump-tree-original, as far as they matter here.
    neg: 0 cannot be negative, 1 may be (a variable), 2 a subtraction."""

    def __init__(self, text, names, report):
        self.t = [(m.group(m.lastindex), m.start(m.lastindex), m.lastindex, m.end()) for m in TOK.finditer(text)]
        self.t = [x for x in self.t if x[0].strip()]
        self.i, self.names, self.report, self.text = 0, names, report, text

    def peek(self, k=0):
        return self.t[self.i + k][0] if self.i + k < len(self.t) else None

    def next(self):
        if self.i >= len(self.t):
            raise Bad
        self.i += 1
        return self.t[self.i - 1]

    def end(self):
        return self.t[self.i - 1][3]

    def expect(self, s):
        if self.next()[0] != s:
            raise Bad

    def say(self, kind, op, n, a, b):
        self.report(kind, op, self.text[a:b].strip())

    def cast(self):
        """At '(': the type of a cast, or None."""
        j, words = self.i + 1, []
        while j < len(self.t) and self.t[j][2] == 4 and TYPEWORD.match(self.t[j][0]):
            words.append(self.t[j][0])
            j += 1
        if not words:
            return None
        star = False
        while j < len(self.t) and self.t[j][0] in ("*", "const", "restrict"):
            star = True
            j += 1
        if j + 1 >= len(self.t) or self.t[j][0] != ")":
            return None
        n = self.t[j + 1]
        if not star and not (n[2] in (1, 2, 3, 4) or n[0] in ("(", "*", "&", "-", "~", "!")):
            return None
        if not star and len(words) == 1 and n[0] in ("*", "&", "-") and not re.match(
                r"^(?:[suf]\d+|int|char|float|double|short|long|unsigned|signed|v[su]\d+|\w+_t|Gfx\w*|[A-Z]\w*)$", words[0]):
            return None
        self.i = j + 1
        return " ".join(words) + (" *" if star else "")

    def unary(self):
        a = self.t[self.i][1] if self.i < len(self.t) else 0
        k = self.peek()
        if k == "(":
            ty = self.cast()
            if ty is not None:
                x = self.unary()
                if ty in SIGNED:
                    if x.last in self.names:
                        return Node(a, self.end(), True, 0)
                    return Node(a, self.end(), x.bf, x.neg)
                if ty in FLOAT:
                    if x.bf and x.neg:
                        self.say(x.neg, "float", x, a, self.end())
                    return Node(a, self.end(), False, 1)
                return Node(a, self.end(), False, 0 if ty.startswith(("u", "vu")) and "*" not in ty else 1)
            self.next()
            x = self.comma()
            self.expect(")")
            return self.postfix(Node(a, self.end(), x.bf, x.neg, x.last))
        if k in ("-", "~"):
            self.next()
            x = self.unary()
            num = self.t[self.i - 1][2] == 3
            return Node(a, self.end(), x.bf, 2)if num or x.bf or k == "-" else Node(a, self.end(), x.bf, 1)
        if k in ("!", "*", "&", "++", "--"):
            self.next()
            self.unary()
            return Node(a, self.end(), False, 0 if k == "!" else 1)
        t, _, kind, _ = self.next()
        if kind == 3:
            return Node(a, self.end(), False, 0)
        if kind in (1, 2):
            return Node(a, self.end(), False, 0)
        if kind == 4:
            if self.peek() == "<" and (t.endswith("_EXPR") or t in ("BIT_FIELD_REF", "VIEW_CONVERT_EXPR")):
                self.next()
                bf, neg = False, 0
                while True:
                    x = self.ternary(noangle=True)
                    bf, neg = bf or x.bf, max(neg, x.neg)
                    if self.peek() == ",":
                        self.next()
                        continue
                    break
                self.expect(">")
                if t in ("ABS_EXPR", "MAX_EXPR", "MIN_EXPR") and bf and neg:
                    self.say(neg, t, None, a, self.end())
                if t in ("SAVE_EXPR", "NON_LVALUE_EXPR", "TARGET_EXPR", "ABS_EXPR", "MAX_EXPR", "MIN_EXPR"):
                    return self.postfix(Node(a, self.end(), bf, neg))
                return self.postfix(Node(a, self.end()))
            return self.postfix(Node(a, self.end(), last=t.split(".")[-1] if "." in t else None))
        raise Bad

    def postfix(self, x):
        while True:
            k = self.peek()
            if k in ("->", "."):
                self.next()
                n = self.next()[0]
                x = Node(x.a, self.end(), last=n.split(".")[-1])
            elif k == "[":
                self.next()
                self.comma()
                self.expect("]")
                x = Node(x.a, self.end())
                if self.peek() is None:
                    return x
            elif k == "(":
                self.next()
                if self.peek() != ")":
                    self.comma()
                self.expect(")")
                x = Node(x.a, self.end())
            elif k in ("++", "--"):
                self.next()
                x = Node(x.a, self.end())
            elif k and k.startswith(".") and len(k) > 1:
                raise Bad
            else:
                return x

    def binary(self, lo, noangle=False):
        x = self.unary()
        while True:
            op = self.peek()
            p = PREC.get(op)
            if p is None or p < lo or (noangle and op == ">"):
                return x
            self.next()
            y = self.binary(p + 1, noangle)
            bf, neg = x.bf or y.bf, max(x.neg, y.neg)
            a, b = x.a, self.end()
            if op in ("<", ">", "<=", ">=", "/", "%") and bf and neg:
                self.say(neg, op, None, a, b)
            if op == ">>" and x.bf and x.neg:
                self.say(x.neg, op, None, a, b)
            if op in ("<", ">", "<=", ">=", "==", "!=", "&&", "||"):
                x = Node(a, b, False, 0)
            elif op == "-":
                x = Node(a, b, bf, 2)
            elif op == "&":
                x = Node(a, b, bf, min(x.neg, y.neg))
            elif op in (">>", "<<"):
                x = Node(a, b, x.bf, x.neg)
            else:
                x = Node(a, b, bf, neg)

    def ternary(self, noangle=False):
        x = self.binary(1, noangle)
        if self.peek() == "?":
            self.next()
            y = self.ternary(noangle)
            self.expect(":")
            z = self.ternary(noangle)
            return Node(x.a, self.end(), y.bf or z.bf, max(y.neg, z.neg))
        if self.peek() in ("=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="):
            self.next()
            y = self.ternary(noangle)
            return Node(x.a, self.end(), y.bf, y.neg)
        return x

    def comma(self):
        x = self.ternary()
        while self.peek() == ",":
            self.next()
            x = self.ternary()
        return x


def build(game, gdir, tmp):
    gcc = shutil.which("powerpc-eabi-gcc")
    if not gcc:
        sys.exit("no powerpc-eabi-gcc: source toolchain/env.sh")
    os.makedirs(tmp + "/bin")
    os.makedirs(tmp + "/d", exist_ok=True)
    for cc in ("powerpc-eabi-gcc", "powerpc-eabi-g++"):
        with open(f"{tmp}/bin/{cc}", "w") as f:
            f.write(WRAPPER.replace("REAL", os.path.join(os.path.dirname(gcc), cc)).replace("TMP", tmp))
        os.chmod(f"{tmp}/bin/{cc}", 0o755)
    r = subprocess.run(["bash", "-c", f"ulimit -v 4000000; nice -n 19 make -k -C {gdir} SHOTS=1 RT_CURRENT=1 "
                        f"BUILD=build/bitfields TARGET={game}-bitfields -j{os.environ.get('JOBS', '2')} "
                        f"{game}-bitfields.elf"],
                       env=dict(os.environ, PATH=tmp + "/bin:" + os.environ["PATH"]), capture_output=True, text=True)
    shutil.rmtree(gdir + "/build/bitfields", ignore_errors=True)
    for p in glob.glob(f"{gdir}/{game}-bitfields.*"):
        os.remove(p)
    return r


def check(game):
    gdir = f"{root}/wii/{game}"
    keep = os.environ.get("KEEP")
    names = bitfield_names(f"{root}/{game}-decomp")
    tmp = tempfile.mkdtemp()
    try:
        have = keep and os.path.isdir(f"{keep}/{game}")
        if not have:
            r = build(game, gdir, tmp)
            if not os.listdir(tmp + "/d"):
                print(r.stderr[-1500:])
                sys.exit(f"{game}: nothing compiled")
            if keep:
                shutil.copytree(tmp + "/d", f"{keep}/{game}")
        src = f"{keep}/{game}" if have else tmp + "/d"
        found, seen, bad = [], collections.Counter(), 0
        for fn in sorted(os.listdir(src)):
            func = "?"
            for line in open(f"{src}/{fn}", errors="replace"):
                m = re.match(r";; Function (\S+)", line)
                if m:
                    func = m[1]
                    continue
                if not any(n in line for n in names if n in line) or "(s32)" not in line and "(int)" not in line \
                        and "(long int)" not in line:
                    continue
                s = simple(line)
                if not s:
                    continue

                def rep(kind, op, text, fn=fn, func=func):
                    k = (fn, func, op, text)
                    seen[k] += 1
                    if seen[k] == 1:
                        found.append((-kind, fn, func, op, text))
                try:
                    p = Parser(s, names, rep)
                    p.comma()
                    if p.peek() is not None:
                        raise Bad
                except (Bad, RecursionError, IndexError):
                    bad += 1
                    if os.environ.get("BAD"):
                        print("?", s[:300])
        found.sort(key=lambda x: x[:3])
        for kind, fn, func, op, text in found:
            print(f"{'minus' if kind == -2 else 'var  '} {fn.replace(',', '/').removesuffix('.o')} {func}: {op}  "
                  f"{text[:200]}")
        c = collections.Counter(-k[0] for k in found)
        print(f"{game}: {c[2]} with a subtraction, {c[1]} with a variable ({len(names)} bit-fields' names, "
              f"{len(os.listdir(src))} files, {bad} lines not understood)")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if len(sys.argv) < 2:
    sys.exit(__doc__)
for g in sys.argv[1:]:
    check(g)
