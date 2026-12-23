#!/usr/bin/env python3
"""Wrappers for calls whose declaration disagrees with the definition about
float arguments.

On MIPS o32 a float argument that follows a non-float one travels in an
integer register, so `f(void *, s32)` and `f(void *, f32)` receive the same
bits and the decomp's declarations can disagree and still match. The
PowerPC passes floats in float registers. (BattleTanx: wii/bt1/NOTES.md,
"Floats passed as integer bits"; fixed there by hand.)

For each function, the definition is the one with a body. For each file
that declares it with a float where the definition has an integer (or the
reverse), this writes a wrapper with that file's signature that converts
the bits and calls the definition, and a make fragment that compiles that
file with -D<function>=<wrapper>.

Usage: gen_float_wrappers.py [--extra] <decomp> <out.c> <out.mk> <build dir> <cpp> <cpp flags...> -- <source>...

--extra: also wrap declarations with more parameters than the definition
(the callee never reads the rest; Tony Hawk's Pro Skater's func_800A85C8).
The shared parameters are compared and converted, the rest dropped.

--renames: a declared name `<f>__<suffix>` with no definition of its own is
a declaration of `<f>` (Hybrid Heaven's decomp renames each function's
callees, `#define f f__caller`, and its linker script ties the names to one
address). The wrapper replaces only the renamed name. Also takes
`<word>_<Capital...>` for a type (its struct names, `<function>_Struct`).

--aliases <readelf -s output>: a declared name with no definition (after
--renames) is a declaration of the function defined at its address in the
N64 build's symbol table, when exactly one function with a body here has
that address (overlays share addresses). Hybrid Heaven calls many functions
by their address name, `func_801C4908` for `objTurnToPoint2`: matched by
name only, the save point's walk-in passed the booth's position as integer
bits and the hero never reached it (wii/hh/NOTES.md). Also stops when such a
name is one of the library's matrix functions (LIBRARY) declared with other
float parameters: those have no body here to wrap, and Hybrid Heaven's
guOrtho, called as func_80031F84, made an empty projection.
"""
import collections
import re
import subprocess
import sys

argv = sys.argv[1:]
extra = renames = False
aliases_file = None
while argv[:1] in (["--extra"], ["--renames"], ["--aliases"]):
    if argv[0] == "--aliases":
        aliases_file = argv[1]
        argv = argv[2:]
        continue
    extra |= argv[0] == "--extra"
    renames |= argv[0] == "--renames"
    argv = argv[1:]
decomp, out_c, out_mk, build = argv[0:4]
rest = argv[4:]
sep = rest.index("--")
cpp, cflags, sources = rest[0], rest[1:sep], rest[sep + 1:]

FLOAT = re.compile(r"\b(f32|float)\b")
DOUBLE = re.compile(r"\b(f64|double)\b")
TYPEWORD = re.compile(r"\b(u8|s8|u16|s16|u32|s32|u64|s64|f32|f64|int|float|double|void|char|short|long|unsigned|"
                      r"signed|struct|union|enum|[A-Z]\w*|\w+_t)\b")
if renames:
    # Hybrid Heaven's struct names: `<function>_Struct`, `<function>_Arg0`.
    TYPEWORD = re.compile(TYPEWORD.pattern[:-3] + r"|[A-Za-z]\w*_[A-Z]\w*)\b")
# Parameters may hold one level of parentheses (`f32 (*m)[4]`), and a
# function may return a pointer to an array: `f32 (*name(params))[4]`
# (Tony Hawk's Pro Skater's matrix functions; without this they had no
# definition here and their float arguments no wrapper).
DECL = re.compile(r"(?:^|[;}\n])\s*((?:[A-Za-z_][\w]*[\s\*]+)+)(\(\s*\*\s*)?(func_8[0-9A-F]{7}|\w+)\s*"
                  r"\(([^()]*(?:\([^()]*\)[^()]*)*)\)\s*(?:\)\s*(?:\[[^\]]*\]\s*)+)?"
                  r"(?:__asm__\s*\(\s*\"(func_8[0-9A-F]{7})\"\s*\)\s*)?([;{])")


def split_params(params):
    out, depth, cur = [], 0, ""
    for c in params:
        depth += (c == "(") - (c == ")")
        if c == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += c
    return out + [cur.strip()]


def kind(t):
    t = t.strip()
    if "*" in t or "[" in t:
        return "p"
    if DOUBLE.search(t):
        return "d"
    if FLOAT.search(t):
        return "f"
    return "i"


decls = collections.defaultdict(list)  # function -> [(source, return kind, [param kinds], has body)]
failed = []  # sources the preprocessor could not read
for src in sources:
    r = subprocess.run([cpp, *cflags, "-E", "-P", "-DTARGET_WII", "-I" + src.rsplit("/", 1)[0], src],
                       cwd=decomp, capture_output=True, text=True)
    if r.returncode:
        failed.append((src, r.stderr.strip().splitlines()[:3]))
        continue
    text = re.sub(r"__attribute__\s*\(\(.*?\)\)", "", r.stdout)
    # C++ files (Tony Hawk's Pro Skater's cc1plus functions) declare and
    # define with `extern "C"`, which the type words above cannot read: without
    # this, func_800A4350 (the camera's field of view) had no definition here
    # and the split-screen cameras passed their float table as integers.
    text = re.sub(r'\bextern\s+"C"\s*', "", text)
    for m in DECL.finditer(text):
        ret, arrayptr, name, params, label, end = m.groups()
        fn = label or name
        if not fn.startswith("func_") and not label:
            fn = name
        if re.search(r"\b(return|if|else|while|for|switch|sizeof|case|goto)\b", ret) or "typedef" in ret:
            continue
        if arrayptr:
            ret += " *"  # returns a pointer to an array
        ps = split_params(params) if params.strip() not in ("", "void") else []
        if any(p == "..." for p in ps):
            continue
        if ps and not all(TYPEWORD.search(p) for p in ps):
            continue  # a call, not a declaration
        decls[fn].append((src, kind(ret) if ret.strip() != "void" else "v", [kind(p) for p in ps], end == "{",
                          ret.strip(), name))

# --aliases: each function or untyped symbol's address in the N64 build.
sym_addr = {}
if aliases_file:
    for line in open(aliases_file):
        f = line.split()
        if len(f) >= 8 and f[3] in ("FUNC", "NOTYPE") and re.fullmatch(r"[0-9a-fA-F]{8}", f[1]):
            sym_addr.setdefault(f[7], int(f[1], 16))
    by_addr = collections.defaultdict(set)  # address -> functions defined (with a body) here
    for name, ds in decls.items():
        if any(d[3] for d in ds) and name in sym_addr:
            by_addr[sym_addr[name]].add(name)

# libultra's functions with float parameters (gu.h; "i" also for pointers).
LIBRARY = {"guOrtho": "ifffffff", "guOrthoF": "ifffffff", "guPerspective": "iifffff", "guPerspectiveF": "iifffff",
           "guFrustum": "ifffffff", "guFrustumF": "ifffffff", "guLookAt": "ifffffffff", "guLookAtF": "ifffffffff",
           "guRotate": "iffff", "guRotateF": "iffff", "guScale": "ifff", "guScaleF": "ifff",
           "guTranslate": "ifff", "guTranslateF": "ifff", "guRotateRPY": "ifff", "guRotateRPYF": "ifff",
           "guAlign": "iffff", "guAlignF": "iffff", "guPosition": "ifffffff", "guPositionF": "ifffffff",
           "sinf": "f", "cosf": "f", "sqrtf": "f"}
if aliases_file:
    lib_addr = {sym_addr[f]: f for f in LIBRARY if f in sym_addr}
    wrong = []
    for fn, ds in decls.items():
        base = fn.split("__")[0] if renames and not fn.startswith("_") else fn
        lib = lib_addr.get(sym_addr.get(fn, sym_addr.get(base, -1)))
        for src, _, params, body, _, _ in ds if lib else []:
            got = "".join("i" if k == "p" else k for k in params)
            if params and not body and any(a != b for a, b in zip(got, LIBRARY[lib])):
                wrong.append(f"  {src}: {base} is {lib}({LIBRARY[lib]}), declared ({got})")
    if wrong:
        sys.exit("gen_float_wrappers: library functions declared with other float parameters "
                 "(correct them under TARGET_WII):\n" + "\n".join(sorted(set(wrong))))

wrappers, mk, n = [], [], 0
TYPES = {"p": "void *", "i": "s32", "f": "f32", "d": "f64", "v": "void"}
for fn, ds in sorted(decls.items()):
    defs = [d for d in ds if d[3]]
    renamed = False
    if not defs and renames and "__" in fn.lstrip("_"):
        base = fn[:len(fn) - len(fn.lstrip("_"))] + fn.lstrip("_").split("__")[0]
        defs = [d for d in decls.get(base, []) if d[3]]
        renamed = True
    if not defs and aliases_file:
        base = fn[:len(fn) - len(fn.lstrip("_"))] + fn.lstrip("_").split("__")[0] if renames else fn
        owners = by_addr.get(sym_addr.get(fn, sym_addr.get(base, -1)), set())
        if len(owners) == 1:
            defs = [d for d in decls[next(iter(owners))] if d[3]]
            renamed = True
    if len(defs) != 1:
        continue
    dsrc, dret, dparams, _, _, dname = defs[0]
    for src, ret, params, body, _, _ in ds:
        # (in the definition's own file only under another name: the same
        # name could not be declared otherwise there)
        if body or (src == dsrc and not renamed) or len(params) < len(dparams) or \
                (len(params) > len(dparams) and not extra):
            continue
        mismatch = any(("f" in (a, b) or "d" in (a, b)) and a != b for a, b in zip(params, dparams))
        rmismatch = ("f" in (ret, dret)) and ret != dret and "v" not in (ret, dret)
        if not (mismatch or rmismatch):
            continue
        if "d" in params + dparams + [ret, dret]:
            sys.stderr.write(f"gen_float_wrappers: {fn} in {src}: doubles, not handled\n")
            continue
        n += 1
        w = f"bt2w_{fn}_{n}"
        real = f"bt2w_real_{n}"
        args = ", ".join(f"{TYPES[k]} a{i}" for i, k in enumerate(params)) or "void"
        rargs = ", ".join(f"{TYPES[k]} a{i}" for i, k in enumerate(dparams)) or "void"
        conv = []
        call = []
        for i, (a, b) in enumerate(zip(params, dparams)):  # a declaration's extra parameters are dropped
            if a == b or {a, b} <= {"p", "i"}:
                call.append(f"({TYPES[b]})a{i}" if a != b else f"a{i}")
            else:
                conv.append(f"    u{i}.{'f' if a == 'f' else 'i'} = {'(s32)' if a == 'p' else ''}a{i};")
                call.append(f"{'(void *)' if b == 'p' else ''}u{i}.{'f' if b == 'f' else 'i'}")
        unions = "".join(f"    Bt2Bits u{i};\n" for i, (a, b) in enumerate(zip(params, dparams))
                         if not (a == b or {a, b} <= {"p", "i"}))
        body_call = f"{real}({', '.join(call)})"
        if ret == "v":
            ret_stmt = f"    {body_call};\n"
        elif dret == "v":
            ret_stmt = f"    {body_call};\n    return 0;\n"
        elif rmismatch:
            ret_stmt = (f"    {{ Bt2Bits r; r.{'f' if dret == 'f' else 'i'} = {body_call}; "
                        f"return r.{'f' if ret == 'f' else 'i'}; }}\n")
        else:
            ret_stmt = f"    return ({TYPES[ret]}){body_call};\n"
        wrappers.append(f"/* {fn}: {src} declares ({', '.join(TYPES[k] for k in params)}), "
                        f"the definition ({dsrc}) takes ({', '.join(TYPES[k] for k in dparams)}). */\n"
                        f"extern {TYPES[dret]} {real}({rargs}) __asm__(\"{dname}\");\n"
                        f"{TYPES[ret]} {w}({args}) {{\n{unions}" + "\n".join(conv) + ("\n" if conv else "") +
                        ret_stmt + "}\n")
        obj = f"{build}/game/{src[:-2]}.o"
        mk.append(f"{obj}: WRAPDEFS += -D{fn}={w}")
        if dname != fn and not renamed:
            mk.append(f"{obj}: WRAPDEFS += -D{dname}={w}")

if failed:
    # A source the preprocessor cannot read (a header missing: toolchain/
    # ultralib not fetched) would silently lose its wrappers, and make would
    # keep the short list: stop instead, writing nothing.
    for src, err in failed[:3]:
        sys.stderr.write(f"gen_float_wrappers: cannot preprocess {src}:\n  " + "\n  ".join(err) + "\n")
    sys.exit(f"gen_float_wrappers: {len(failed)} source(s) could not be preprocessed")

with open(out_c, "w") as f:
    f.write("/* Generated by gen_float_wrappers.py - do not edit. */\n")
    f.write("typedef unsigned char u8;\ntypedef int s32;\ntypedef unsigned int u32;\ntypedef float f32;\n"
            "typedef double f64;\ntypedef union { f32 f; s32 i; } Bt2Bits;\n\n")
    f.write("\n".join(wrappers))
with open(out_mk, "w") as f:
    f.write("# Generated by gen_float_wrappers.py - do not edit.\n" + "\n".join(mk) + "\n")
sys.stderr.write(f"gen_float_wrappers: {n} wrappers\n")
