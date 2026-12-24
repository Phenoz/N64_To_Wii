#!/usr/bin/env python3
"""Lay out a function's stack locals as the N64 had them.

Decomps name a function's stack variables after their offset in the MIPS
frame (`f32 sp38; f32 sp3C; f32 sp40;`), and some code passes the address
of one and reads the next ones through it: `func(&sp38)` for a vector made
of three separately declared floats. On the N64 they were neighbours; the
PowerPC compiler places locals as it likes, so the callee read other
variables (Elmo's Letter Adventure's camera took its pitch from the wrong
float). In each function that takes such an address or declares an array
among them, this puts every `spXX` local into one buffer, each at offset
0xXX, through a macro:

    union { char b0[0x38 + sizeof(f32)]; ... long long align; } cc_frame;
    #define sp38 (*(f32 *)((char *)&cc_frame + 0x38))

Initialisers become assignments in place. Functions with a declaration it
cannot read are left alone.

Usage: sp_frame.py <in.c> <out.c>   (in place ok)
"""
import os
import re
import sys

DEF = re.compile(r"^[A-Za-z_][\w \t\*]*?\b\w+\s*\([^;{}]*\)\s*\{", re.M)
DECL = re.compile(r"^([ \t]*)((?:register\s+|static\s+)*)([A-Za-z_][\w \t]*?[\w\*])\s*(\**)\s*\b(sp([0-9A-Fa-f]+))\b"
                  r"\s*((?:\[[^\]]*\])*)\s*(=\s*[^;]*)?;[ \t]*(//[^\n]*)?\n", re.M)


def body_end(text, i):
    depth = 1
    while i < len(text):
        c = text[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i
        elif c in "\"'":
            q = c
            i += 1
            while i < len(text) and text[i] != q:
                i += 2 if text[i] == "\\" else 1
        elif text.startswith("/*", i):
            i = text.find("*/", i) + 1
        elif text.startswith("//", i):  # an apostrophe in it is no quote
            i = text.find("\n", i)
            if i < 0:
                return -1
        i += 1
    return -1


def rewrite_body(body):
    decls = []
    for m in DECL.finditer(body):
        # Only the function's own top level (depth 0 inside the body).
        pre = body[:m.start()]
        if pre.count("{") != pre.count("}"):
            continue
        if "static" in m[2] or re.match(r"(return|goto|case|else|do|sizeof)\b", m[3]):
            continue
        decls.append(m)
    if len(decls) < 2:
        return None
    names = {m[5] for m in decls}
    escapes = any(re.search(r"&\s*" + n + r"\b", body) for n in names) or any(m[7] for m in decls)
    if not escapes:
        return None
    sizes, defines, out, pos = [], [], [], 0
    for m in decls:
        t = (m[3] + " " + m[4]).strip()
        if m[7]:
            ref = f"(*({t} (*){m[7]})((char *)&cc_frame + 0x{m[6]}))"
            sz = f"sizeof({t}{m[7]})"
        else:
            ref = f"(*({t} *)((char *)&cc_frame + 0x{m[6]}))"
            sz = f"sizeof({t})"
        sizes.append(f"0x{m[6]} + {sz}")
        defines.append(f"#define {m[5]} {ref}\n")
        out.append(body[pos:m.start()])
        if m[8]:
            init = m[8][1:].strip()
            if init.startswith("{"):
                return None  # an aggregate initialiser
            out.append(f"{m[1]}{m[5]} = {init};\n")
        pos = m.end()
    out.append(body[pos:])
    # A union is as large as its largest member: the frame up to the end
    # of the variable that reaches furthest.
    members = " ".join(f"char b{i}[{s}];" for i, s in enumerate(sizes))
    head = f"\n    union {{ {members} long long align; }} cc_frame;\n" + "".join(defines)
    tail = "".join(f"#undef {m[5]}\n" for m in decls)
    return head, "".join(out), tail


def main(src, dst):
    text = open(src, errors="replace").read()
    # SP_FRAME_ONLY=<regex>: only files whose path matches (for bisecting).
    only = os.environ.get("SP_FRAME_ONLY")
    if only and not re.search(only, src):
        if src != dst:
            open(dst, "w").write(text)
        return
    res, pos, n = [], 0, 0
    for m in DEF.finditer(text):
        if m.start() < pos:
            continue
        end = body_end(text, m.end())
        if end < 0:
            continue
        r = rewrite_body(text[m.end():end])
        if r is None:
            continue
        head, body, tail = r
        # Declarations stay first: the buffer and macros go before them.
        res.append(text[pos:m.end()])
        res.append(head + body + "}\n" + tail)
        pos = end + 1
        n += 1
    res.append(text[pos:])
    open(dst, "w").write("".join(res))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
