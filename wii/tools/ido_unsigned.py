#!/usr/bin/env python3
"""Casts of a float to an unsigned integer, as the N64's compiler did them.

C leaves open what (u32)x is for a negative x. IDO gave all ones for any
negative number (0xFF for a u8, 0xFFFF for a u16); GCC on the Wii gives the low
bits of the negative integer: a colour of `(u8)(sin * 40.0f) + 0x96` stood
still for half of its wave on the N64 and swung the other way on the Wii
(Hybrid Heaven's obj018Pulse).

Every `(u8)x`, `(u16)x` and `(u32)x` becomes F2U(u8, x), a macro that asks the
compiler for x's type: a float or double goes through ido_f2u, anything else
is the cast it was. For decomps built with IDO. Conversions without a cast
(`byte = float`) are not found here: wii/tools/number_check.sh lists those that
get a negative number while the game runs.

Usage: ido_unsigned.py <in.c> <out.c>     (in place ok; line numbers stay)
"""
import re
import sys

HEAD = ("static __inline__ unsigned int ido_f2u(double x) { return !(x > -1.0) ? 0xFFFFFFFFu : (unsigned int)x; }\n"
        "#define F2U_FLOAT(x) (__builtin_types_compatible_p(__typeof__((0, x)), float) || "
        "__builtin_types_compatible_p(__typeof__((0, x)), double))\n"
        "#define F2U(t, x) ((t)__builtin_choose_expr(F2U_FLOAT(x), "
        "ido_f2u(__builtin_choose_expr(F2U_FLOAT(x), x, 0.0)), x))\n")
TYPE = re.compile(r"\(\s*(?:(?:const|volatile|struct|union|enum|unsigned|signed)\s+)*"
                  r"(?:(?:[us](?:8|16|32|64)|f32|f64|float|double|int|char|short|long|void|unsigned|signed)\s*\**|"
                  r"[A-Za-z_]\w*\s*\*+)(?:\s*\*)*\s*\)")
CAST = re.compile(r"\(\s*(u8|u16|u32)\s*\)")
WORD = re.compile(r"[A-Za-z_]\w*")
NUMBER = re.compile(r"(?:0[xX][0-9a-fA-F]+[uUlL]*|(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?[fFuUlL]*)")
SPACE = re.compile(r"(?:\s|/\*.*?\*/)*", re.S)


def close(t, i):
    """After the bracket that closes the one at t[i]; -1: none."""
    depth = 0
    while i < len(t):
        c = t[i]
        if c in "([":
            depth += 1
        elif c in ")]":
            depth -= 1
            if not depth:
                return i + 1
        elif c in "\"'":
            q, i = c, i + 1
            while i < len(t) and t[i] != q:
                i += 2 if t[i] == "\\" else 1
        elif c in "{};":
            return -1
        i += 1
    return -1


def operand(t, i):
    """After the operand of a cast that ends at i; -1: this is no cast."""
    while True:
        i = SPACE.match(t, i).end()
        m = TYPE.match(t, i)
        if m:
            i = m.end()
        elif t[i:i + 2] in ("++", "--"):
            i += 2
        elif t[i:i + 1] and t[i] in "-+~!*&":
            i += 1
        else:
            break
    if t[i:i + 1] == "(":
        i = close(t, i)
    else:
        m = WORD.match(t, i) or NUMBER.match(t, i)
        if not m or m[0] == "sizeof":
            return -1
        i = m.end()
    while i > 0:
        j = SPACE.match(t, i).end()
        if t[j:j + 1] and t[j] in "([":
            i = close(t, j)
        elif t[j:j + 2] in ("++", "--"):
            i = j + 2
        elif t[j:j + 2] == "->" or (t[j:j + 1] == "." and not t[j + 1:j + 2].isdigit()):
            m = WORD.match(t, SPACE.match(t, j + (2 if t[j] == "-" else 1)).end())
            if not m:
                return -1
            i = m.end()
        else:
            return i
    return -1


def rewrite(t):
    out, at, n = [], 0, 0
    for m in CAST.finditer(t):
        if m.start() < at:
            continue
        before = t[:m.start()].rstrip()[-1:]
        end = operand(t, m.end()) if not (before.isalnum() or before == "_") or t[:m.start()].rstrip().endswith("return") else -1
        if end < 0:
            continue
        inner, k = rewrite(t[m.end():end])
        # A number or an address alone is no float; # and \ belong to a macro.
        if re.fullmatch(r"\s*(?:&.*|" + NUMBER.pattern + r")", inner, re.S) and "." not in inner or "#" in inner:
            continue
        out += [t[at:m.start()], f"F2U({m[1]}, ({inner}))"]
        at, n = end, n + 1 + k
    return "".join(out) + t[at:], n


if __name__ == "__main__":
    src, dst = sys.argv[1:3]
    text = open(src, encoding="utf-8", errors="surrogateescape").read()
    new, n = rewrite(text)
    if n:
        new = HEAD + f'#line 1 "{src}"\n' + new
    open(dst, "w", encoding="utf-8", errors="surrogateescape").write(new)
