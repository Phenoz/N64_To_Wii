#!/usr/bin/env python3
"""Rewrite calls through a function-pointer cast whose parameters disagree
with the function's definition about floats.

TheGh0stShip's decomps call functions through casts that match the MIPS
code: `((s32 (*)(s32, s32, s32, f32))guPerspectiveF)(m, n, 0x42200000, ...)`
passes 40.0f as its bits in an integer register, which is where MIPS o32
puts a float that follows an integer argument. The PowerPC passes floats in
float registers, so the callee read other values (Elmo's Letter Adventure's
projection matrix came out all zeros). gen_float_wrappers.py (wii/bt2)
handles declarations that disagree; this handles the casts.

Each argument is matched to the definition's parameter that takes the same
o32 argument words (for a cast with no parameter list, by the arguments'
types at compile time: rewrite_unprototyped): an integer where the definition has a float becomes
the float with those bits, and the reverse; a 64-bit integer for a double
likewise; a 12-byte struct (Vec3) passed by value for three floats becomes
its three floats. The call is then made through a cast to the definition's
own parameter types. Calls that cannot be matched are left alone and listed.

Usage:
  cast_calls.py index <out.tsv> <source>...        the definitions, once
  cast_calls.py rewrite <index.tsv> <in.c> <out.c>  each file (in place ok)
"""
import re
import sys

SCALAR = {"s8", "u8", "s16", "u16", "s32", "u32", "int", "char", "short", "long", "unsigned", "signed", "void",
          "OSPri", "OSId", "OSMesg", "OSIntMask", "uintptr_t", "size_t", "Gfx", "Mtx", "Acmd"}
DEF = re.compile(r"(?:^|[;}\n])[ \t]*((?:static\s+)?[A-Za-z_][\w \t\*]*?)\b(\w+)\s*\(([^()]*(?:\([^()]*\)[^()]*)*)\)\s*\{",
                 re.M)
# ((ret (*)(params))name)( ; params may hold one level of parentheses
# (`f32 (*)[4]`, a pointer to an array).
CAST = re.compile(r"\(\(\s*([A-Za-z_][\w \t\*]*?)\s*\(\s*\*\s*\)\s*\(((?:[^()]|\([^()]*\))*)\)\s*\)\s*&?\s*([A-Za-z_]\w*)\s*\)\s*\(")


def kind(param):
    """F float, D double, L 64-bit integer, V3 a 12-byte vector by value,
    I everything else (integers, pointers, arrays: one word), ? unknown."""
    p = re.sub(r"\b(const|volatile|register|struct|union|enum)\b", " ", param).strip()
    if not p or p == "void":
        return None
    if "*" in p or "[" in p or "(" in p:
        return "I"
    words = p.split()
    t = " ".join(words[:-1]) if len(words) > 1 else words[0]
    if re.search(r"\b(f32|float)\b", t):
        return "F"
    if re.search(r"\b(f64|double)\b", t):
        return "D"
    if re.search(r"\b(s64|u64)\b|long\s+long", t):
        return "L"
    if all(w in SCALAR for w in t.split()):
        return "I"
    if re.search(r"Vec3", t):
        return "V3"
    return "?"


def split_top(s):
    out, depth, cur = [], 0, ""
    for ch in s:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def kinds(params):
    ps = split_top(params)
    if not ps or ps == ["void"]:
        return []
    return [kind(p) for p in ps]


def slots(ks):
    """o32 argument words: each parameter's first word."""
    out, w = [], 0
    for k in ks:
        if k in ("D", "L"):
            w += w & 1
            out.append(w)
            w += 2
        elif k == "V3":
            out.append(w)
            w += 3
        else:
            out.append(w)
            w += 1
    return out


def do_index(out, sources):
    with open(out, "w") as f:
        for src in sources:
            text = open(src, errors="replace").read()
            for m in DEF.finditer(text):
                name = m[2]
                if name in ("if", "while", "for", "switch", "return", "sizeof"):
                    continue
                ks = kinds(m[3])
                if ks is None or any(k in ("?", None) for k in ks):
                    continue
                f.write(f"{name}\t{','.join(ks)}\n")


CTYPE = {"I": "int", "F": "float", "D": "double", "L": "long long"}
HELPERS = """/* cast_calls.py */
static inline float cc_i2f(int i) { union { int i; float f; } u; u.i = i; return u.f; }
static inline int cc_f2i(float f) { union { int i; float f; } u; u.f = f; return u.i; }
static inline double cc_l2d(long long l) { union { long long l; double d; } u; u.l = l; return u.d; }
static inline long long cc_d2l(double d) { union { long long l; double d; } u; u.d = d; return u.l; }
"""


def find_close(text, i):
    """Index of the ')' closing the '(' before i."""
    depth = 1
    while i < len(text):
        c = text[i]
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return i
        elif c in "\"'":
            q = c
            i += 1
            while i < len(text) and text[i] != q:
                i += 2 if text[i] == "\\" else 1
        i += 1
    return -1


def literal_kind(a):
    if re.fullmatch(r"-?(\d+\.\d*|\.\d+|\d+)([eE][-+]?\d+)?[fF]", a) or re.fullmatch(r"-?\d*\.\d+([eE][-+]?\d+)?f?", a):
        return "F" if a.endswith(("f", "F")) else "D"
    return "I"


def rewrite_unprototyped(ret, name, args, defk, types=None):
    """A call through `(T (*)())`: the arguments' types are known only to
    the compiler. Each goes, promoted as an unprototyped call promotes it,
    into a buffer laid out as o32's argument words (a struct by value takes
    its size, a double two aligned words), and the definition's parameters
    are read from those words. With `types` (a cast's parameter types, one
    of them a struct by value), each argument is first converted to its
    parameter's type, as the prototype does."""
    if "?" in defk or "V3" in defk:
        return None
    if types is None and len(args) == len(defk) and all(k == "I" for k in defk):
        return None  # integers and pointers only: the same either way
    words = max(slots(defk + ["I"])[-1], 1) + 8
    pre = []
    for i, a in enumerate(args):
        if types is not None:
            # converted as the prototype converts it, then widened to a
            # word as o32 passes a char or short
            pre.append(f"__typeof__({types[i]}) cc_r{i} = ({a});")
            pre.append(f"__typeof__(__builtin_choose_expr(__builtin_classify_type(cc_r{i}) == 1 && sizeof(cc_r{i}) < 4, "
                       f"(int)0, cc_r{i})) cc_t{i} = cc_r{i};")
            continue
        # float -> double, short/char -> int, arrays and functions -> pointers
        promo = (f"__builtin_choose_expr(__builtin_types_compatible_p(__typeof__({a}), float), (double)0, "
                 f"__builtin_choose_expr(__builtin_classify_type({a}) == 5, (void *)0, "
                 f"__builtin_choose_expr(__builtin_classify_type({a}) == 1 && sizeof((0, ({a}))) < 4, (int)0, ({a}))))")
        # (sizeof of `(0, a)`: an array of unknown size, `extern u8 D_x[]`,
        # decays to a pointer there instead of having no size)
        pre.append(f"__typeof__({promo}) cc_t{i} = ({a});")
    pre.append(f"int cc_w[{words}] = {{0}}; unsigned int cc_o = 0;")
    for i in range(len(args)):
        t = f"cc_t{i}"
        pre.append(f"cc_o = (cc_o + (__alignof__({t}) > 4 ? 7u : 3u)) & ~(__alignof__({t}) > 4 ? 7u : 3u); "
                   f"if (cc_o + sizeof({t}) <= sizeof(cc_w)) __builtin_memcpy((char *)cc_w + cc_o, &{t}, sizeof({t})); "
                   f"cc_o += (sizeof({t}) + 3u) & ~3u;")
    conv = []
    for k, w in zip(defk, slots(defk)):
        if k == "I":
            conv.append(f"cc_w[{w}]")
        elif k == "F":
            conv.append(f"cc_i2f(cc_w[{w}])")
        else:
            ll = f"(long long)(((unsigned long long)(unsigned int)cc_w[{w}] << 32) | (unsigned int)cc_w[{w + 1}])"
            conv.append(ll if k == "L" else f"cc_l2d({ll})")
    proto = ", ".join(CTYPE[k] for k in defk) or "void"
    return "({ " + " ".join(pre) + f" (({ret} (*)({proto})){name})({', '.join(conv)}); }})"


def rewrite_call(ret, cast_params, name, args, defk):
    if cast_params.strip() == "":
        return rewrite_unprototyped(ret, name, args, defk)
    else:
        ck = kinds(cast_params)
        if ck is None or None in ck:
            return None
        if any(k in ("?", "V3") for k in ck):
            # A struct passed by value: o32 passes its words as arguments,
            # the PowerPC a pointer to a copy. Laid out word by word.
            ts = []
            for t in split_top(cast_params):
                # A parameter declared as an array is a pointer.
                m = re.fullmatch(r"([^\[]*?)\s*\[[^\]]*\]((?:\[[^\]]*\])*)", t) if "(*)" not in t else None
                ts.append(f"{m[1]} (*){m[2]}" if m and m[2] else f"{m[1]} *" if m else t)
            if len(ts) != len(args) or any("..." in t for t in ts):
                return None
            return rewrite_unprototyped(ret, name, args, defk, ts)
        ck = ck[:len(args)] + ["I"] * (len(args) - len(ck))
    if ck == defk[:len(ck)] and len(ck) >= len(defk):
        return None  # agrees
    cs, ds = slots(ck), slots(defk)
    pre, conv = [], []
    for di, (dk, dw) in enumerate(zip(defk, ds)):
        expr = None
        for ci, (k, w) in enumerate(zip(ck, cs)):
            a = args[ci]
            if k == "V3" and w <= dw < w + 3 and dk == "F":
                tmp = f"cc_v{ci}"
                if not any(p.startswith(f"__typeof__({a}) {tmp}") for p in pre):
                    pre.append(f"__typeof__({a}) {tmp} = ({a});")
                expr = f"((float *)&{tmp})[{dw - w}]"
                break
            if w != dw:
                continue
            if k == dk or (k == "I" and dk == "I"):
                expr = f"({a})"
            elif k == "I" and dk == "F":
                expr = f"cc_i2f({a})"
            elif k == "F" and dk == "I":
                expr = f"cc_f2i({a})"
            elif k == "L" and dk == "D":
                expr = f"cc_l2d({a})"
            elif k == "D" and dk == "L":
                expr = f"cc_d2l({a})"
            else:
                return None
            break
        if expr is None:
            if all(w + (2 if k in "DL" else 3 if k == "V3" else 1) <= dw for k, w in zip(ck, cs)):
                expr = "0"  # not passed: whatever was in the register on the N64
            else:
                return None
        conv.append(expr)
    proto = ", ".join(CTYPE[k] for k in defk) or "void"
    call = f"(({ret} (*)({proto})){name})({', '.join(conv)})"
    if pre:
        call = "({ " + " ".join(pre) + " " + call + "; })"
    return call


def do_rewrite(index, src, out):
    defs = {}
    for line in open(index):
        n, ks = line.rstrip("\n").split("\t")
        defs.setdefault(n, []).append(ks.split(",") if ks else [])
    text = open(src, errors="replace").read()
    res, pos, changed, skipped = [], 0, 0, []
    for m in CAST.finditer(text):
        if m.start() < pos:
            continue
        name = m[3]
        ds = defs.get(name)
        if not ds or len({tuple(d) for d in ds}) != 1:
            continue
        close = find_close(text, m.end())
        if close < 0:
            continue
        args = split_top(text[m.end():close])
        new = rewrite_call(m[1].strip(), m[2], name, args, ds[0])
        if new is None:
            ck = kinds(m[2]) if m[2].strip() else ["?"] * len(args)
            if ck != ds[0][:len(ck)] and "F" in "".join(ds[0]) + "".join(ck or []):
                skipped.append(name)
            continue
        res.append(text[pos:m.start()])
        res.append(new)
        pos = close + 1
        changed += 1
    res.append(text[pos:])
    text = "".join(res)
    # Direct calls through a declaration with no parameter list, `s32
    # guScaleF();`, are calls through `(s32 (*)())` too.
    for m in re.finditer(r"(?:^|[;}\n])[ \t]*(?:extern\s+)?([A-Za-z_][\w \t\*]*?)\b(\w+)\s*\(\s*\)\s*;", text):
        name, ret = m[2], m[1].strip()
        ds = defs.get(name)
        if not ds or len({tuple(d) for d in ds}) != 1 or ret in ("return", "else"):
            continue
        if re.search(r"\b" + name + r"\s*\((?!\s*\))[^;{]*\)\s*;", text[:m.start()] + text[m.end():].split("{", 1)[0]):
            continue  # also declared with parameters
        res, pos = [], 0
        for c in re.finditer(r"(?<![\w)>.])" + name + r"\s*\(", text):
            if c.start() < pos or text[c.end():c.end() + 1] == ")" and text[c.end() + 1:c.end() + 2] == ";":
                continue
            close = find_close(text, c.end())
            if close < 0:
                continue
            # The definition itself (`void f(void)\n{`) or another
            # declaration (`extern s32 f(void *);`), not a call.
            if text[close + 1:].lstrip().startswith("{") or text[c.end():close].strip() == "void":
                continue
            line = text[text.rfind("\n", 0, c.start()) + 1:c.start()]
            if re.match(r"\s*extern\b", line) and "=" not in line:
                continue  # `extern s32 a(), b();`
            if re.search(r"[\w\*]\s*$", line) and not re.search(r"(return|else|case|=|\(|,|!|&&|\|\||\?|:|;|\{|\})\s*$", line):
                continue
            new = rewrite_unprototyped(ret, name, split_top(text[c.end():close]), ds[0])
            if new is None:
                continue
            res.append(text[pos:c.start()])
            res.append(new)
            pos = close + 1
            changed += 1
        res.append(text[pos:])
        text = "".join(res)
    if changed:
        text = HELPERS + text
    open(out, "w").write(text)
    if skipped:
        sys.stderr.write(f"cast_calls: {src}: left alone: {' '.join(skipped)}\n")


if __name__ == "__main__":
    if sys.argv[1] == "index":
        do_index(sys.argv[2], sys.argv[3:])
    else:
        do_rewrite(sys.argv[2], sys.argv[3], sys.argv[4])
