#!/usr/bin/env python3
"""Cut values of 8 and 16 bits down where the N64's compilers did.

A decomp file often declares a function its own way: `extern u16 rnd(void);`
for one that returns an s32, `f(s32 slot)` for one that takes a u8. On the N64
the function cut its own narrow parameters, whatever the caller did, and GCC's
callers cut a narrow result. GCC for the PowerPC takes it that the function
has cut its result and the caller its arguments. BattleTanx's random numbers,
`rnd() * range / 65535`, were computed with all 32 bits.

IDO's callers do not cut a result: they use all of the register, and cut only
what goes into a narrow variable, as C does with an int. So with --ido the
call gives an int (Hybrid Heaven: `s8 randInt()` in a sum gave 0 to 199, and
-128 to 127 with a cut; seen in its code, 2026-12-27).

  rnd()   ->   ((u16)rnd())        with rnd declared to return an int
  f(x)    ->   f((u8)(int)(x))     for a parameter the definition has as u8
  ((u8 (*)(s32))g)(x)   ->   (u8)((int (*)(s32))g)(x)
with --ido the first and the last without their cast.

Only calls whose declaration and definition differ are touched. Line numbers
stay.

Usage (sources relative to the current directory, as the Makefile names them):
  narrow_calls.py index <out.tsv> <source>...               what to cut, by file
  narrow_calls.py rewrite [--ido] <index.tsv> <source> <in> <out>
                                                            one file (- for a pipe)
  narrow_calls.py list <source>...                          the index, to read
"""
import collections
import os
import re
import sys

NARROW = {"u8": "u8", "unsigned char": "u8", "s8": "s8", "signed char": "s8", "char": "s8",
          "u16": "u16", "unsigned short": "u16", "unsigned short int": "u16", "short unsigned int": "u16",
          "s16": "s16", "short": "s16", "short int": "s16", "signed short": "s16"}
WIDE = {"s32", "u32", "int", "unsigned", "unsigned int", "signed int", "long", "unsigned long", "signed", "uintptr_t", "intptr_t", "OSPri", "OSId"}
C_OF = {"u8": "unsigned char", "s8": "signed char", "u16": "unsigned short", "s16": "short"}
NTYPE = r"(?:unsigned\s+char|signed\s+char|unsigned\s+short(?:\s+int)?|signed\s+short|short(?:\s+int)?|char|[us](?:8|16))"
WORDS = {"if", "while", "for", "switch", "return", "sizeof", "do", "else", "case", "goto", "typedef"}
HEAD = re.compile(r"(?:(?<=[;{}\n])|^)([ \t]*)((?:(?:extern|static|inline|const|volatile|__inline__|INLINE)\s+)*)((?:struct\s+|union\s+|enum\s+)?[A-Za-z_]\w*(?:\s+(?:char|short|int|long|unsigned|signed))*)([\s\*]+)(\w+)(\s*)\(")
QUAL = re.compile(r"\b(?:const|volatile|register|extern|static|inline|__inline__|INLINE)\b")


def blank(text, keep_macros=False):
    """The text with comments, strings and (unless told otherwise) preprocessor lines as spaces."""
    def spaces(m):
        return re.sub(r"[^\n]", " ", m[0])
    text = re.sub(r"/\*.*?\*/|//[^\n]*|\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])*'", spaces, text, flags=re.S)
    return text if keep_macros else re.sub(r"(?m)^[ \t]*#(?:\\\n|[^\n])*", spaces, text)


def close(text, i):
    """Index of the bracket that closes the one before i."""
    depth = 1
    for m in re.compile(r"[()]").finditer(text, i):
        depth += 1 if m[0] == "(" else -1
        if not depth:
            return m.start()
    return -1


def split(s):
    out, depth, at = [], 0, 0
    for i, c in enumerate(s):
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        elif c == "," and not depth:
            out.append((at, i))
            at = i + 1
    return out + [(at, len(s))] if s.strip() else []


def kind(typ):
    """A type's name: u8, s8, u16, s16, 'wide', or None for all others."""
    t = " ".join(QUAL.sub(" ", typ).split())
    if "*" in t or "[" in t or "(" in t:
        return "wide"
    return NARROW.get(t) or ("wide" if t in WIDE else None)


def param_kind(p):
    p = " ".join(QUAL.sub(" ", p).split())
    if not p or p in ("void", "...") or "*" in p or "[" in p or "(" in p:
        return None
    w = p.split()
    return kind(" ".join(w[:-1]) if len(w) > 1 and w[-1] not in ("int", "char", "short", "long", "unsigned", "signed") else p)


def wii(text):
    """The text with what the Wii build leaves out (#ifdef TARGET_WII) as empty lines."""
    out, stack = [], []
    for line in text.split("\n"):
        t = line.strip()
        if re.match(r"#\s*if", t):
            m = re.match(r"#\s*(ifdef|ifndef)\s+TARGET_WII\b", t)
            stack.append(None if not m else m[1] == "ifdef")
        elif re.match(r"#\s*else\b", t) and stack and stack[-1] is not None:
            stack[-1] = not stack[-1]
        elif re.match(r"#\s*endif\b", t) and stack:
            stack.pop()
        out.append("" if any(x is False for x in stack) else line)
    return "\n".join(out)


def functions(code):
    """(name, label, is it the definition, return kind, parameters, start of its type, end of its type, name's start) for each."""
    for m in HEAD.finditer(code):
        name, typ = m[5], m[3]
        if name in WORDS or typ.split()[0] in WORDS:
            continue
        end = close(code, m.end())
        if end < 0:
            continue
        after = re.match(r"\s*(?:__asm__\s*\(\s*(\"?)[^()]*\)\s*)?(?:__attribute__\s*\(\(.*?\)\)\s*)?([;,{]|[A-Za-z_])", code[end + 1:end + 400])
        if not after:
            continue
        ps = code[m.end():end]
        yield name, end + 1, after[2] not in ";,", kind(typ + m[4]), ps, m.start(3), m.end(3), m.start(5), after[2] not in "{;,", re.search(r"\bstatic\b", m[2]) is not None


def label(raw, at):
    m = re.match(r"\s*__asm__\s*\(\s*\"(\w+)\"\s*\)", raw[at:at + 300])
    return m[1] if m else None


def index(sources):
    """[(file, function, what the result is cut to or -, 'position:type[:the declaration's own narrow type],...' or -)]"""
    defs, decls = collections.defaultdict(list), {}
    for src in sources:
        try:
            raw = wii(open(src, encoding="latin-1").read())
        except OSError:
            continue
        code = blank(raw)
        labels, own, seen = {}, set(), {}
        found = list(functions(code))
        for name, at, *_ in found:
            if label(raw, at):
                labels[name] = label(raw, at)
        for name, at, is_def, ret, ps, _, _, _, old, static in found:
            params = [] if old or ps.strip() in ("", "void") else [param_kind(ps[a:b]) for a, b in split(ps)]
            if is_def:
                own.add(name)
                if not static:
                    defs[labels.get(name, name)].append((ret, None if old else params, src))
            elif static:
                own.add(name)
            else:
                seen.setdefault(name, (ret, params, not ps.strip()))
        decls[src] = {n: (labels.get(n, n),) + v for n, v in seen.items() if n not in own}
    res = []
    for src, names in sorted(decls.items()):
        for name, (key, ret, params, bare) in sorted(names.items()):
            ds = defs.get(key)
            if not ds:
                continue
            cut = ret if ret in C_OF and any(d[0] is not None and d[0] != ret for d in ds) else "-"
            cuts = []
            if all(d[1] == ds[0][1] for d in ds) and ds[0][1]:
                for i, t in enumerate(ds[0][1]):
                    if t in C_OF and (i >= len(params) if bare else i < len(params) and params[i] is not None and params[i] != t):
                        cuts.append(f"{i}:{t}" + (f":{params[i]}" if i < len(params) and params[i] in C_OF else ""))
            if cut != "-" or cuts:
                res.append((src, name, cut, ",".join(cuts) or "-"))
    return res


CASTCALL = re.compile(r"\(\s*\(\s*(" + NTYPE + r")(\s*\(\s*\*\s*\)\s*\()")


def rewrite(text, cuts, ido=False):
    """cuts: {function: (result, {position: type})}. Returns the new text."""
    code = blank(text)
    macros = blank(text, True)
    ins = []  # (position, order, characters to drop, what to put there)
    skip = set()
    for name, at, is_def, ret, ps, t0, t1, n0, *_ in functions(code):
        if name in cuts:
            skip.add(n0)
            if is_def:
                continue
            if cuts[name][0] != "-":
                ins.append((t0, 0, t1 - t0, "int"))
            start = at - 1 - len(ps)
            for i, (a, b) in enumerate(split(ps)):
                if len(cuts[name][1].get(i, ())) > 1:  # declared narrow as well, of another kind
                    m = re.search(r"\b" + NTYPE + r"\b", ps[a:b])
                    if m:
                        ins.append((start + a + m.start(), 0, len(m[0]), "int"))
    for name, (cut, params) in cuts.items():
        for m in re.finditer(r"(?<![\w.])(?<!->)" + re.escape(name) + r"\s*\(", macros):
            if m.start() in skip or re.search(r"#\s*(define|undef)\s+$", macros[max(0, m.start() - 40):m.start()]):
                continue
            end = close(macros, m.end())
            if end < 0:
                continue
            args = split(macros[m.end():end])
            for i, t in params.items():
                if i < len(args):
                    a, b = args[i]
                    ins.append((m.end() + a, 2, 0, "".join(f"({C_OF[x]})" for x in t) + "(int)("))
                    ins.append((m.end() + b, 1, 0, ")"))
            if cut != "-" and not ido:
                ins.append((m.start(), 2, 0, f"(({C_OF[cut]})"))
                ins.append((end + 1, 1, 0, ")"))
    for m in CASTCALL.finditer(macros):
        end = close(macros, m.start() + 1)
        if end >= 0 and re.match(r"\s*\(", macros[end + 1:end + 40]):
            if not ido:
                ins.append((m.start(), 2, 0, f"({m[1]})"))
            ins.append((m.start(1), 0, len(m[1]), "int"))
    out, pos = [], 0
    for at, _, drop, put in sorted(ins, key=lambda x: (x[0], x[1])):
        out += [text[pos:at], put]
        pos = at + drop
    return "".join(out) + text[pos:]


def main():
    a = [x for x in sys.argv[1:] if x != "--ido"]
    if a[:1] == ["index"] and len(a) > 2:
        new = "".join("\t".join(r) + "\n" for r in index(a[2:]))
        if not os.path.exists(a[1]) or open(a[1]).read() != new:  # its date stays with its contents: no rebuild
            open(a[1], "w").write(new)
    elif a[:1] == ["list"] and len(a) > 1:
        for r in index(a[1:]):
            print("\t".join(r))
    elif a[:1] == ["rewrite"] and len(a) == 5:
        cuts = {}
        for l in open(a[1]):
            src, name, cut, params = l.rstrip("\n").split("\t")
            if src == a[2]:
                cuts[name] = cut, {int(p.split(":")[0]): p.split(":")[1:] for p in params.split(",") if p != "-"}
        text = sys.stdin.buffer.read().decode("latin-1") if a[3] == "-" else open(a[3], encoding="latin-1", newline="").read()
        text = rewrite(text, cuts, "--ido" in sys.argv)
        if a[4] == "-":
            sys.stdout.buffer.write(text.encode("latin-1"))
        else:
            open(a[4], "w", encoding="latin-1", newline="").write(text)
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
