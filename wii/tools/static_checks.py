#!/usr/bin/env python3
"""Look through a decompilation (and the Wii build) for code that worked on
the N64 by accident and will misbehave in a native port. Each check comes
from a real bug; see PORTING.md.

Usage: static_checks.py <game>        (e.g. sk2; reads wii/<game>/game.conf)
Needs `source toolchain/env.sh` (uses powerpc-eabi-readelf, which reads the
MIPS ELF too). Exits 1 if anything is reported that is not listed in
wii/<game>/checks-reviewed.txt.

Checks:
  overlay-call   Code calls or takes the address of a function or variable in
                 an overlay, at an address other overlays share. The original
                 reached whichever overlay was loaded; the decomp had to pick
                 one name for the address, and the port links every overlay at
                 once, so the call goes to the overlay that name belongs to.
                 Decide per call which overlay is loaded at that point.
  dropped-arg    A call through a cast to a no-argument type, e.g.
                 ((void (*)(void))fn)(). Matching decomps do this where the
                 original left the argument in a register. On the Wii the
                 callee gets garbage.
  arg-count      A function declared with fewer parameters than its
                 definition takes (same failure as dropped-arg). Check what
                 the original leaves in those registers at each call (often
                 the caller's own arguments). Declarations with more
                 parameters are not reported: the callee ignores the extras.
                 Also calls through a pointer set to a function (`p = &f;`)
                 with fewer arguments than that function takes.
                 Calls through an unprototyped declaration, f(), are counted
                 one by one.
  placement      (games with N64_FIXED_RANGES) A variable the N64 build has in
                 a fixed range sits at a different address in the Wii build,
                 so its neighbours differ from the original's and overflows
                 land somewhere else. Usually a section attribute the
                 Makefile's sed does not strip.

  endless-loop   A loop in the Wii build of a game function that can never
                 end: a backward branch over a body with no call, return or
                 conditional branch. The source loops until a pointer into one
                 variable reaches the address of the next one (fine on the
                 N64); GCC may decide pointers to different objects are never
                 equal and drop the exit. Snowboard Kids' initMenuAssetHandles
                 overwrote all memory this way. Usual fix: -fno-tree-pta, or
                 a patch.

  short-array    A struct member declared with one element, `T name[1];`,
                 followed by more members, and indexed somewhere with an index
                 other than 0. Decomps write [1] where the real size is
                 unknown; IDO indexed past it, GCC may assume the index is 0
                 (Pilotwings 64's uvDobjModel then found no free part
                 transform and the title logo and aircraft were never drawn).
                 Fix: declare the real size under TARGET_WII. Field names like
                 unk0 recur across structs, so check the struct of each use.

  small-local    A local array passed to a function whose definition declares
                 that parameter as a bigger array of the same type, e.g. an
                 f32[3] given to a function that writes f32[3][3]. On the N64
                 the rest landed in spare stack; on the Wii it overwrites saved
                 registers (Banjo-Kazooie's animMtxList_setBoned: every
                 animated model invisible, then crashes). Fix: the real size
                 under TARGET_WII. Callees without a declaration get no
                 warning from GCC, so this is the only net.

  arg-order      A call argument that is a comma expression assigning a
                 variable another argument of the same call reads, e.g.
                 f(p, (p = 0, x)). Matching decomps keep these where the
                 original compiler evaluated arguments left to right; GCC on
                 the Wii may evaluate the comma expression first, so the
                 other argument sees the new value (a game's
                 sky_draw_strip passed its display list pointer as 0 and the
                 game hung). Fix: drop the assignment under TARGET_WII.

  callback-type  A function passed as an argument where the callee's parameter
                 is a typedef'd function pointer, the two disagreeing on
                 whether a parameter is a float (a game
                 crashed loading a level).

  param-type     A parameter whose type differs between the definition and a
                 declaration callers use, where the Wii passes it differently:
                 an integer in one and a float in the other (MIPS passed both
                 in integer registers, the PowerPC passes floats in float
                 registers), or a u8/s8/u16/s16 in the definition that callers
                 declare as 32 bits. MIPS callees masked such an argument;
                 GCC on the Wii trusts the caller to have narrowed it
                 (BattleTanx's ai_set_indexed_float got key 0x1002 for index
                 2 and wrote 16 KB past the unit; the AI never gave orders).
                 Functions are matched by __asm__ label, else by name; for
                 narrow parameters only calls passing a constant that does
                 not fit are reported. Fix: mask or convert in the definition
                 under TARGET_WII.

  no-return      A function with a return type but no return statement.
                 The original left the value it wanted in v0 from a call or a
                 computation just before; GCC on the Wii returns whatever r3
                 holds (a game's
                 volume getter returned nothing: its music played at volume 0).
                 Fix: return the value under TARGET_WII.

  stack-varargs  A function taking `...` that reads its extra arguments
                 through the address of a parameter, e.g. ap = (char *)&count
                 + 4, or a home-made va_start of that form. MIPS callers left
                 the arguments in the stack slots right after the named
                 ones; the PowerPC passes them in registers and a save area
                 elsewhere, so the walk reads the caller's frame (Tony Hawk's
                 Pro Skater's menu builder got no items, its sound functions
                 played random sounds). Fix: <stdarg.h> under TARGET_WII.

  local-addr     A function returning the address of one of its own
                 (non-static) locals, return &r. The N64 build read it back
                 before anything overwrote the stack; GCC on the Wii returns
                 a null pointer instead (Tony Hawk's Pro Skater crashed when
                 a level started). Fix: make the local static under
                 TARGET_WII if every caller copies the value at once.

  two-names      One N64 address reached under two names in the same file:
                 a field, index or offset of one variable lands on another
                 variable (or both names are at one address). The decomp
                 named the original's accesses as it found them; GCC takes
                 different variables never to overlap, so it may reorder or
                 drop accesses between the two names (Hybrid Heaven's
                 fileStreamEnd cleared D_8008D54C[4], which is
                 gMainWork.unk42A0, around an inlined fileStreamBegin that
                 sets it: the clear was dropped, the file stream stayed busy
                 and the next room change was refused). Index offsets are
                 counted in bytes, so wider arrays give some false reports.
                 Fix: use one name under TARGET_WII.

checks-reviewed.txt: one entry per line, "<check> <file> <symbol>" as printed
in brackets after each report, with a comment saying why it is fine.
"""
import collections, glob, os, re, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.abspath(os.path.join(here, "..", ".."))

if len(sys.argv) != 2:
    sys.exit(__doc__)
game = sys.argv[1]
gdir = os.path.join(root, "wii", game)

def read_conf(path):
    conf = {}
    for line in open(path):
        line = line.split("#", 1)[0].strip()
        if "=" in line:
            k, v = line.split("=", 1)
            conf[k.strip()] = v.strip().strip('"')
    return conf

conf = read_conf(os.path.join(gdir, "game.conf"))
decomp = os.path.join(root, conf["decomp"])
n64_elf = os.path.join(decomp, conf["n64_elf"]) if "n64_elf" in conf else None  # optional: the
# overlay-call and placement checks need it; the rest read the sources
wii_elf = os.path.join(gdir, conf["wii_elf"])
fixed = ""
defined = {"TARGET_WII": "1"}  # macros the Wii build defines (-DNAME[=value])
for line in open(os.path.join(gdir, "Makefile")):
    m = re.match(r"N64_FIXED_RANGES\s*:?=\s*(\S+)", line)
    if m:
        fixed = m[1]
    for name, val in re.findall(r"-D(\w+)(?:=(\S+))?", line):
        defined[name] = val or "1"

reviewed = set()
rpath = os.path.join(gdir, "checks-reviewed.txt")
if os.path.exists(rpath):
    for line in open(rpath):
        parts = line.split("#", 1)[0].split()
        if len(parts) >= 3:
            reviewed.add(tuple(parts[:3]))

reports = []  # (check, file, symbol, message)

def report(check, file, symbol, msg):
    reports.append((check, file, symbol, msg))

def readelf(args, path):
    if path is None:
        return ""
    return subprocess.run(["powerpc-eabi-readelf"] + args + [path], capture_output=True, text=True).stdout

# --- sections and symbols of the N64 build ----------------------------------
sections = {}  # index -> (name, addr, size)
for line in readelf(["-S", "-W"], n64_elf).splitlines():
    m = re.match(r"\s*\[\s*(\d+)\]\s+(\S+)\s+\S+\s+([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)", line)
    if m:
        sections[m[1]] = (m[2], int(m[3], 16), int(m[4], 16))

def parse_syms(text):
    out = []
    for line in text.splitlines():
        p = line.split()
        if len(p) >= 8 and p[3] in ("FUNC", "OBJECT") and p[6].isdigit():
            out.append((int(p[1], 16), int(p[2], 0) if p[2].isdigit() else int(p[2], 16), p[3], p[6], p[7]))
    return out

n64_syms = parse_syms(readelf(["-s", "-W"], n64_elf))
sym_section = {name: sections.get(ndx, ("?",))[0] for _, _, _, ndx, name in n64_syms}

# Overlays: RAM sections whose address ranges overlap another section's.
ram = [(k, v) for k, v in sections.items() if v[1] >= 0x80000000 and v[2] > 0]
overlay = set()
for k, (n, a, sz) in ram:
    for k2, (n2, a2, sz2) in ram:
        if k != k2 and a < a2 + sz2 and a2 < a + sz:
            overlay.add(n)

# --- which section each source file's code and data ended up in ------------
def file_section(src):
    rel = os.path.relpath(src, decomp)
    for cand in (os.path.join(decomp, "build", rel[:-2] + ".o"), os.path.join(decomp, "build", rel + ".o")):
        if os.path.exists(cand):
            names = [s[4] for s in parse_syms(readelf(["-s", "-W"], cand))]
            c = collections.Counter(sym_section[n] for n in names if n in sym_section)
            return c.most_common(1)[0][0] if c else None
    return None

def wii_lines(path):
    """The file's lines, with the branch the Wii build does not compile
    blanked out, for #ifdef/#ifndef/#if of a macro the Makefile defines
    (TARGET_WII: the port's own fixes; AVOID_UB and the like)."""
    out, stack = [], []  # stack entries: None (other #if), True/False (in Wii branch?)
    for line in open(path, errors="replace"):
        t = line.strip()
        if re.match(r"#\s*if(n?def)?\b", t):
            m = re.match(r"#\s*(ifdef|ifndef)\s+(\w+)\s*(?:/[*/].*)?$", t) or re.match(r"#\s*(if)\s+(\w+)\s*(?:/[*/].*)?$", t)
            if not m or m[2] not in defined:
                stack.append(None)
            elif m[1] == "if":
                stack.append(defined[m[2]] not in ("0", "0x0"))
            else:
                stack.append(m[1] == "ifdef")
        elif re.match(r"#\s*else\b", t) and stack and stack[-1] is not None:
            stack[-1] = not stack[-1]
        elif re.match(r"#\s*endif\b", t) and stack:
            stack.pop()
        out.append("" if any(x is False for x in stack) else line)
    return out

sources = sorted(glob.glob(os.path.join(decomp, "src", "**", "*.c"), recursive=True))
src_section = {f: file_section(f) for f in sources}

# --- overlay-call ------------------------------------------------------------
if overlay:
    by_addr = collections.defaultdict(set)
    for addr, size, kind, ndx, name in n64_syms:
        sec = sections.get(ndx, ("?",))[0]
        if sec in overlay and not sec.endswith("_bss") and not name.startswith("gcc2_compiled") and "." not in name:
            by_addr[addr].add((name, sec))
    shared = {}
    for addr, names in by_addr.items():
        if len({s for _, s in names}) > 1:
            for name, sec in names:
                shared[name] = (addr, sec, sorted(n for n, s in names if s != sec))
    if shared:
        pat = re.compile(r"\b(" + "|".join(map(re.escape, sorted(shared, key=len, reverse=True))) + r")\b")
        for f in sources:
            fsec = src_section.get(f)
            if fsec is None:
                continue
            rel = os.path.relpath(f, decomp)
            for i, line in enumerate(wii_lines(f), 1):
                code = line.split("//", 1)[0]
                if re.match(r"\s*(extern\b|#|\*|/\*)", code):
                    continue
                for m in pat.finditer(code):
                    name = m[1]
                    addr, sec, others = shared[name]
                    if sec == fsec:
                        continue
                    before, after = code[:m.start()].rstrip(), code[m.end():].lstrip()
                    if not (before.endswith("&") or after.startswith("(") or after.startswith(")") or after[:1] in ",;["):
                        continue
                    if re.match(r"\s*[\w\s\*]+\b" + re.escape(name) + r"\s*\([^)]*\)\s*[;{]", code):
                        continue  # a declaration
                    report("overlay-call", rel, name,
                           f"{rel}:{i}: {name} is at 0x{addr:08x} in {sec}; also there: "
                           f"{', '.join(others[:4])}{'...' if len(others) > 4 else ''}\n      {line.strip()[:110]}")

# --- dropped-arg -------------------------------------------------------------
cast_call = re.compile(r"\(\s*\(\s*\w[\w\s\*]*\(\s*\*\s*\)\s*\(\s*void\s*\)\s*\)\s*&?\s*(\w+)\s*\)\s*\(\s*\)")
for f in sources:
    rel = os.path.relpath(f, decomp)
    for i, line in enumerate(wii_lines(f), 1):
        for m in cast_call.finditer(line):
            report("dropped-arg", rel, m[1], f"{rel}:{i}: {line.strip()[:110]}")

# --- arg-order ---------------------------------------------------------------
comma_arg = re.compile(r"[(,]\s*\(\s*((?:[A-Za-z_][\w.\[\]>-]*\s*=(?!=)[^,()]*(?:\([^()]*\)[^,()]*)*,\s*)+)[^()]*(?:\([^()]*\)[^()]*)*\)")
for f in sources:
    rel = os.path.relpath(f, decomp)
    text = "\n".join(wii_lines(f))
    pos = 0
    for stmt in re.split(r"[;{}]", text):
        start = text.find(stmt, pos)
        pos = start + len(stmt) if start >= 0 else pos
        if "=" not in stmt or not re.search(r"\w\s*\(", stmt):
            continue
        for m in comma_arg.finditer(stmt):
            names = set(re.findall(r"([A-Za-z_]\w*)\s*(?:\[[^\]]*\])?\s*=(?!=)", m[1]))
            rest = stmt[:m.start() + 1] + stmt[m.end():]
            used = [n for n in names if re.search(r"(?<![\w.>])" + re.escape(n) + r"\b", rest)]
            if used:
                line = text.count("\n", 0, start + m.start()) + 1
                report("arg-order", rel, used[0], f"{rel}:{line}: {' '.join(m[0].split())[:110]}")

# --- arg-count ---------------------------------------------------------------
proto = re.compile(r"^\s*(?:extern\s+|static\s+|inline\s+)*[A-Za-z_][\w\s\*]*?\b(\w+)\s*\(([^;{)]*(?:\([^)]*\)[^;{)]*)*)\)\s*([;{])", re.M)
def nparams(p):
    p = re.sub(r"/\*.*?\*/", "", p).strip()
    if p in ("", "void"):
        return 0
    depth, n = 0, 1
    for c in p:
        depth += c == "("
        depth -= c == ")"
        n += c == "," and depth == 0
    return n
decls, defs = collections.defaultdict(set), {}
unspec = collections.defaultdict(set)  # name -> files declaring it f()
decl_text = {}  # file -> its text as compiled for the Wii
headers = glob.glob(os.path.join(decomp, "include", "**", "*.h"), recursive=True) + \
          glob.glob(os.path.join(decomp, "src", "**", "*.h"), recursive=True)
for f in sources + headers:
    rel = os.path.relpath(f, decomp)
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m[0].count("\n"), "".join(wii_lines(f)), flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    decl_text[rel] = text
    for m in proto.finditer(text):
        name, params, end = m.groups()
        if name in ("if", "while", "for", "switch", "return", "sizeof") or "..." in params:
            continue
        if end == "{":
            defs[name] = (nparams(params), rel)
        elif re.sub(r"/\*.*?\*/", "", params).strip():  # `f()` leaves the parameters unspecified
            decls[name].add((nparams(params), rel))
        else:
            unspec[name].add(rel)
for name, (n, rel) in sorted(defs.items()):
    for dn, drel in sorted(decls.get(name, ())):
        if dn < n and drel.endswith(".h"):
            called = True  # a header: its includers may call it
        elif dn < n:
            # Only calls through this declaration matter; a file that takes
            # the address (a table) or calls through a cast is fine.
            called = any(not re.match(r"\s*(?:extern\s+|static\s+)*[A-Za-z_][\w\s\*]*\b" + re.escape(name) + r"\s*\([^;{]*\)\s*;", line)
                         for line in decl_text[drel].splitlines() if re.search(r"\b" + re.escape(name) + r"\s*\(", line))
        if dn < n and called:  # more arguments than the definition takes are ignored
            report("arg-count", drel, name, f"{name}: declared with {dn} parameter(s) in {drel}, defined with {n} in {rel}")
    # `f()` declarations: GCC takes any call, so count each call's arguments
    # (Tony Hawk's Pro Skater's func_800A9958 called func_800A9D64() with none).
    for drel in sorted(unspec.get(name, ())):
        if n == 0:
            continue
        t = decl_text[drel]
        for c in re.finditer(r"(?<![\w.>])" + re.escape(name) + r"\s*\(", t):
            pre = t[t.rfind("\n", 0, c.start()) + 1:c.start()]
            if re.match(r"\s*(?:extern\s+|static\s+|inline\s+)*(?!return\b|else\b)[A-Za-z_][\w\s\*]*$", pre):
                continue  # the declaration itself
            depth, i = 1, c.end()
            while depth and i < len(t):
                depth += (t[i] == "(") - (t[i] == ")")
                i += 1
            args = t[c.end():i - 1].strip()
            k = 0 if not args else nparams(args)
            if k < n:
                line = t.count("\n", 0, c.start()) + 1
                report("arg-count", drel, name, f"{drel}:{line}: {name} declared () and called with {k} argument(s); defined with {n} in {rel}")
                break

# Calls through a function pointer set to a known function (`p = &f;`,
# `p = f;`): each call against the function's parameters. Hot Wheels Turbo
# Racing's menus called sysInputIsKeyHeld(pad), set to Input_IsKeyHeld(pad,
# key): the key was still in a1 from the caller on the N64, and the menus
# never saw a button on the Wii.
# Only pointers declared at file scope (a local of the same name, such as
# a `callback` read from a table, is another variable).
global_ptrs = set()
for t in decl_text.values():
    global_ptrs.update(re.findall(r"^(?:extern\s+|static\s+)?[A-Za-z_][\w\s\*]*\(\s*\*\s*(\w+)\s*\)\s*\(", t, re.M))
    global_ptrs.update(re.findall(r"^(?:extern\s+|static\s+)?void\s*\*\s*(\w+)\s*;", t, re.M))
ptr_targets = collections.defaultdict(set)
for rel, t in decl_text.items():
    for m in re.finditer(r"(?<![\w.>])(\w+)\s*=\s*(?:\([^()]*(?:\([^()]*\))?[^()]*\)\s*)?&?\s*(\w+)\s*;", t):
        if m[2] in defs and m[1] not in defs and m[1] in global_ptrs:
            ptr_targets[m[1]].add(m[2])
for rel, t in sorted(decl_text.items()):
    local = set(re.findall(r"^[ \t]+[A-Za-z_][\w\s\*]*\(\s*\*\s*(\w+)\s*\)\s*\(", t, re.M))
    for c in re.finditer(r"(?<![\w.>*])(\w+)\s*\(", t):
        if c[1] not in ptr_targets or c[1] in local:
            continue
        n = min(defs[f][0] for f in ptr_targets[c[1]])
        depth, i = 1, c.end()
        while depth and i < len(t):
            depth += (t[i] == "(") - (t[i] == ")")
            i += 1
        args = t[c.end():i - 1].strip()
        k = 0 if not args or args == "void" else nparams(args)
        if k < n:
            line = t.count("\n", 0, c.start()) + 1
            fns = "/".join(sorted(ptr_targets[c[1]]))
            report("arg-count", rel, c[1], f"{rel}:{line}: {c[1]} called with {k} argument(s); it is set to {fns}, which takes {n}")

# --- short-array ---------------------------------------------------------------
short = {}  # member name -> file declaring it
short_all = collections.defaultdict(set)  # member name -> every file declaring it
texts = {}
for f in sources + headers:
    rel = os.path.relpath(f, decomp)
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m[0].count("\n"), "".join(wii_lines(f)), flags=re.S)
    # `extern "C"` (Tony Hawk's Pro Skater's C++ files) hides a definition
    # from the signature pattern: func_800A4350's float parameters went
    # unchecked while a C caller passed them as s32.
    texts[rel] = re.sub(r'\bextern\s+"C"\s*', "", re.sub(r"//[^\n]*", "", text))
    for st in re.finditer(r"\b(?:struct|union)\s*\w*\s*\{", texts[rel]):
        depth, i, t = 1, st.end(), texts[rel]
        while depth and i < len(t):
            depth += (t[i] == "{") - (t[i] == "}")
            i += 1
        body = t[st.end():i - 1]
        for m in re.finditer(r"\b(\w+)\s*\[\s*1\s*\]\s*;\s*(\S)", body):
            name, following = m.groups()
            if following != "}" and not re.match(r"pad|unused", name, re.I):
                short.setdefault(name, rel)
                short_all[name].add(rel)
for name, decl in sorted(short.items()):
    use = re.compile(r"(?:\.|->)\s*" + re.escape(name) + r"\s*\[\s*(?!0\s*\])")
    # A file that declares the member [1] and indexes it itself: its own struct.
    own = [d for d in sorted(short_all[name]) if use.search(texts[d])]
    for d in own:
        line = texts[d].count("\n", 0, use.search(texts[d]).start()) + 1
        report("short-array", d, name, f"{name}[1] declared and indexed in {d}:{line}")
    if own:
        continue
    for rel, text in sorted(texts.items()):
        m = use.search(text)
        if m:
            line = text.count("\n", 0, m.start()) + 1
            report("short-array", rel, name, f"{name}[1] (declared in {decl}, more members after it) indexed at {rel}:{line}")
            break

# --- small-local -------------------------------------------------------------
ELEM = {"f32": 4, "float": 4, "s32": 4, "u32": 4, "int": 4, "f64": 8, "double": 8,
        "s16": 2, "u16": 2, "short": 2, "s8": 1, "u8": 1, "char": 1, "Mtx": 64, "MtxF": 64}
def arr_bytes(typ, dims):
    if typ not in ELEM:
        return None
    n = ELEM[typ]
    for d in re.findall(r"\[\s*([^\]]*)\]", dims):
        if not re.fullmatch(r"0x[0-9a-fA-F]+|\d+", d.strip()):
            return None
        n *= int(d.strip(), 0)
    return n
def split_args(s):
    out, depth, cur = [], 0, ""
    for c in s:
        if c == "," and depth == 0:
            out.append(cur); cur = ""
            continue
        depth += c in "([{"
        depth -= c in ")]}"
        cur += c
    return out + [cur]
func_def = re.compile(r"^[A-Za-z_][\w \t\*]*?\b(\w+)\s*\(([^;{)]*)\)\s*\{", re.M)
param_arr = {}  # function -> {index: (bytes, type)}
bodies = []     # (rel, start offset, body text)
for rel, text in texts.items():
    if not rel.endswith(".c"):
        continue
    for m in func_def.finditer(text):
        name, params = m.groups()
        if name in ("if", "while", "for", "switch"):
            continue
        pa = {}
        for k, p in enumerate(split_args(params)):
            pm = re.match(r"\s*(?:const\s+)?(\w+)\s+(\w+)\s*((?:\[[^\]]*\]\s*)+)$", p)
            if pm and (b := arr_bytes(pm[1], pm[3])):
                pa[k] = (b, pm[1])
        if pa:
            param_arr[name] = pa
        depth, i = 1, m.end()
        while depth and i < len(text):
            depth += (text[i] == "{") - (text[i] == "}")
            i += 1
        bodies.append((rel, m.end(), text[m.end():i - 1]))
for rel, start, body in bodies:
    local = {}
    for lm in re.finditer(r"^\s*(\w+)\s+(\w+)\s*((?:\[[^\]]*\]\s*)+);", body, re.M):
        b = arr_bytes(lm[1], lm[3])
        if b:
            local[lm[2]] = (b, lm[1])
    if not local:
        continue
    for cm in re.finditer(r"\b(\w+)\s*\(", body):
        callee = cm[1]
        if callee not in param_arr:
            continue
        depth, i = 1, cm.end()
        while depth and i < len(body):
            depth += (body[i] == "(") - (body[i] == ")")
            i += 1
        for k, a in enumerate(split_args(body[cm.end():i - 1])):
            a = re.sub(r"^\s*&\s*(\w+)\s*\[\s*0\s*\]\s*$", r"\1", a).strip()
            if a in local and k in param_arr[callee]:
                have, need = local[a][0], param_arr[callee][k][0]
                if need > have and local[a][1] == param_arr[callee][k][1]:
                    line = texts[rel].count("\n", 0, start + cm.start()) + 1
                    report("small-local", rel, f"{callee}:{a}",
                           f"{rel}:{line}: {a} ({have} bytes) passed to {callee}, whose parameter {k + 1} is {need} bytes")

# --- no-return ---------------------------------------------------------------
ret_def = re.compile(r"^((?:static\s+|inline\s+|const\s+|unsigned\s+|signed\s+)*[A-Za-z_]\w*[\s\*]+)(\w+)\s*\(([^;{)]*)\)\s*\{", re.M)
for rel, text in texts.items():
    if not rel.endswith(".c"):
        continue
    text = re.sub(r"/\*.*?\*/", lambda c: "\n" * c[0].count("\n"), text, flags=re.S)
    for m in ret_def.finditer(text):
        rtype, name = " ".join(m[1].split()), m[2]
        if name in ("if", "while", "for", "switch") or re.search(r"\b(void|typedef|return|else)\b", rtype) and "*" not in rtype:
            continue
        depth, i = 1, m.end()
        while depth and i < len(text):
            depth += (text[i] == "{") - (text[i] == "}")
            i += 1
        body = text[m.end():i - 1]
        if re.search(r"\breturn\b|\b__asm__\b|\basm\s*\(|\bwhile\s*\(\s*(1|TRUE|true)\s*\)|\bfor\s*\(\s*;\s*;\s*\)", body):
            continue
        line = text.count("\n", 0, m.start()) + 1
        report("no-return", rel, name, f"{rel}:{line}: {rtype} {name}() has no return statement")

# --- stack-varargs -------------------------------------------------------------
va_def = re.compile(r"^[A-Za-z_][\w\s\*]*?\b(\w+)\s*\(([^;{)]*\.\.\.\s*)\)\s*\{", re.M)
home_va = re.compile(r"#\s*define\s+va_start\s*\([^)]*\)\s*\([^\n]*&")
for rel, text in texts.items():
    if not rel.endswith(".c"):
        continue
    for m in va_def.finditer(text):
        params = [re.findall(r"\w+", q)[-1] for q in m[2].split(",") if re.findall(r"\w+", q) and "..." not in q]
        depth, i = 1, m.end()
        while depth and i < len(text):
            depth += (text[i] == "{") - (text[i] == "}")
            i += 1
        body = text[m.end():i - 1]
        uses_home = home_va.search(text) and re.search(r"\bva_start\s*\(", body)
        walked = [q for q in params if re.search(r"&\s*" + re.escape(q) + r"\b(?!\s*(->|\[|\.))", body)]
        if walked or uses_home:
            line = text.count("\n", 0, m.start()) + 1
            how = f"&{walked[0]}" if walked else "a home-made va_start"
            report("stack-varargs", rel, m[1], f"{rel}:{line}: {m[1]}(..., ...) reads its extra arguments through {how}")

# --- local-addr ----------------------------------------------------------------
fn_def = re.compile(r"^[A-Za-z_][\w\s\*]*?\b(\w+)\s*\([^;{)]*\)\s*\{", re.M)
for rel, text in texts.items():
    if not rel.endswith(".c"):
        continue
    for m in fn_def.finditer(text):
        if m[1] in ("if", "while", "for", "switch"):
            continue
        depth, i = 1, m.end()
        while depth and i < len(text):
            depth += (text[i] == "{") - (text[i] == "}")
            i += 1
        body = text[m.end():i - 1]
        for r in re.finditer(r"\breturn\s*\(?\s*&\s*(\w+)\s*\)?\s*;", body):
            name = r[1]
            decl = re.search(r"^\s*(?!return\b)((?:static\s+)?)[A-Za-z_][\w\s\*]*?\b" + re.escape(name) + r"\s*(\[[^\]]*\]\s*)*(=[^;]*)?;", body, re.M)
            if decl and not decl[1]:
                line = text.count("\n", 0, m.start() + len(m[0]) + r.start()) + 1
                report("local-addr", rel, m[1], f"{rel}:{line}: {m[1]}() returns the address of its local {name}")

# --- param-type ----------------------------------------------------------------
NARROW = {"u8", "s8", "u16", "s16", "char", "short", "unsigned char", "signed char",
          "unsigned short", "signed short", "short int", "unsigned short int"}
WIDE = {"s32", "u32", "int", "unsigned", "unsigned int", "signed int", "long", "unsigned long", "signed", "uintptr_t", "intptr_t"}
FLOAT = {"f32", "float"}
# Also `T (*name(params))[N]`, a function returning a pointer to an array
# (Tony Hawk's Pro Skater's matrix rotations: missed, their float angle went
# unreported and unconverted).
sig = re.compile(r"(?:^|[;}])\s*((?:extern\s+|static\s+|inline\s+|const\s+)*[A-Za-z_][\w\s\*]*?)(?:\(\s*\*\s*)?\b(\w+)\s*\(([^;{}()]*(?:\([^()]*\)[^;{}()]*)*)\)\s*"
                 r"(?:\)\s*(?:\[[^\]]*\]\s*)+)?(?:__asm__\s*\(\s*\"(\w+)\"\s*\))?\s*([;{])", re.M)
def param_kind(p):
    p = re.sub(r"\b(?:const|volatile|register)\b", "", p).strip()
    if not p or "*" in p or "[" in p or "(" in p:
        return None
    words = p.split()
    typ = " ".join(words[:-1]) if len(words) > 1 and words[-1] not in ("int", "char", "short", "long", "unsigned", "signed") else " ".join(words)
    if typ in NARROW:
        return "narrow:" + typ
    if typ in WIDE:
        return "wide:" + typ
    if typ in FLOAT:
        return "float:" + typ
    return None
# Games that convert float/integer mismatches with generated wrappers
# (BattleTanx: Global Assault's gen_float_wrappers.py) list them in
# build/wrappers.mk as "<object>: WRAPDEFS += -D<function>=<wrapper>".
wrapped = set()  # (source path relative to the decomp, function)
wmk = os.path.join(gdir, "build", "wrappers.mk")
if os.path.exists(wmk):
    for line in open(wmk):
        m = re.match(r"build/game/(\S+)\.o:\s*WRAPDEFS\s*\+=\s*(.*)", line)
        if m:
            for d in re.findall(r"-D(\w+)=", m[2]):
                wrapped.add((m[1] + ".c", d))
                # Hybrid Heaven's renamed declarations, `f__caller`
                # (gen_float_wrappers.py --renames): a declaration of f.
                core = d.lstrip("_")
                if "__" in core:
                    wrapped.add((m[1] + ".c", d[:len(d) - len(core)] + core.split("__")[0]))
psigs = collections.defaultdict(list)  # key -> [(is_def, rel, [kinds], name as written)]
for rel, text in texts.items():
    labels = {}
    found = []
    for m in sig.finditer(text):
        name, params, label, end = m[2], m[3], m[4], m[5]
        if name in ("if", "while", "for", "switch", "return", "sizeof") or "..." in params:
            continue
        if label:
            labels[name] = label
        found.append((name, params, label, end))
    for name, params, label, end in found:
        plist = [] if params.strip() in ("", "void") else split_args(params)
        psigs[label or labels.get(name, name)].append((end == "{", rel, [param_kind(x) for x in plist], name))
RANGE = {"u8": (0, 0xFF), "unsigned char": (0, 0xFF), "s8": (-0x80, 0x7F), "signed char": (-0x80, 0x7F), "char": (-0x80, 0xFF),
         "u16": (0, 0xFFFF), "unsigned short": (0, 0xFFFF), "unsigned short int": (0, 0xFFFF),
         "s16": (-0x8000, 0x7FFF), "short": (-0x8000, 0x7FFF), "short int": (-0x8000, 0x7FFF), "signed short": (-0x8000, 0x7FFF)}
def literal(a):
    a = a.strip()
    m = re.fullmatch(r"(-?)\s*(0[xX][0-9a-fA-F]+|\d+)[uUlL]*", a)
    return int(m[1] + m[2], 0) if m else None
# libultra's own prototypes (PR/*.h, wherever the decomp keeps them) stand in
# for a definition the decomp does not have in src/: the library the Wii build
# compiles from lib/ (Turok 2 passed alSndpSetPitch's f32 as an s32 through a
# declaration of its own; its sound effects played silent).
libsigs = {}
for h in sorted(glob.glob(os.path.join(decomp, "**", "PR", "*.h"), recursive=True)):
    hrel = os.path.relpath(h, decomp)
    htext = re.sub(r"/\*.*?\*/", lambda m: "\n" * m[0].count("\n"), open(h, errors="replace").read(), flags=re.S)
    htext = re.sub(r"//[^\n]*", "", htext)
    for m in sig.finditer(htext):
        name, params, end = m[2], m[3], m[5]
        if end != ";" or name in ("if", "while", "for", "switch", "return", "sizeof") or "..." in params:
            continue
        plist = [] if params.strip() in ("", "void") else split_args(params)
        libsigs.setdefault(name, (True, hrel, [param_kind(x) for x in plist], name))
for key, entries in sorted(psigs.items()):
    defs_ = [e for e in entries if e[0]]
    if not defs_ and key in libsigs:
        defs_ = [libsigs[key]]
        entries = [e for e in entries if "/PR/" not in "/" + e[1]]
    if len(defs_) != 1:
        continue
    _, drel, dk, _ = defs_[0]
    for is_def, rel, kinds, name in entries:
        if is_def:
            continue
        for i, (a, b) in enumerate(zip(dk, kinds)):
            if not a or not b or a == b:
                continue
            ca, cb = a.split(":")[0], b.split(":")[0]
            if "float" in (ca, cb) and ca != cb:
                if (rel, name) in wrapped:
                    continue
                report("param-type", rel, f"{key}:{i + 1}",
                       f"{key} parameter {i + 1}: {a.split(':')[1]} in the definition ({drel}), {b.split(':')[1]} in {rel}")
            elif ca == "narrow" and cb == "wide":
                lo, hi = RANGE.get(a.split(":")[1], (None, None))
                if lo is None:
                    continue
                text = texts[rel]
                for cm in re.finditer(r"(?<![\w.>])" + re.escape(name) + r"\s*\(", text):
                    depth, j = 1, cm.end()
                    while depth and j < len(text):
                        depth += (text[j] == "(") - (text[j] == ")")
                        j += 1
                    args = split_args(text[cm.end():j - 1])
                    v = literal(args[i]) if i < len(args) else None
                    if v is not None and not lo <= v <= hi:
                        line = text.count("\n", 0, cm.start()) + 1
                        report("param-type", rel, f"{key}:{i + 1}",
                               f"{rel}:{line}: {name} passes {args[i].strip()} as parameter {i + 1}, {a.split(':')[1]} in the definition ({drel}), {b.split(':')[1]} here")
                        break

# --- callback-type -------------------------------------------------------------
# A function passed as an argument where the callee's parameter is a typedef'd
# function pointer, and one types a parameter as a float where the other has
# an integer (a game's callback, called with three floats before a record,
# declared them s32: on the Wii it took its record pointer from the wrong
# register and wrote to address 3).
fptypes = {}  # typedef name -> [kinds]
for rel, text in texts.items():
    for m in re.finditer(r"typedef\s+[\w\s\*]+?\(\s*\*\s*(\w+)\s*\)\s*\(([^()]*)\)\s*;", text):
        plist = [] if m[2].strip() in ("", "void") else split_args(m[2])
        fptypes.setdefault(m[1], [param_kind(x) for x in plist])
def_params = {}  # function -> its parameters' declared types, as written
fdefs = {}       # function -> (rel, [kinds])
for rel, text in texts.items():
    if not rel.endswith(".c"):
        continue
    for m in sig.finditer(text):
        name, params, end = m[2], m[3], m[5]
        if end != "{" or name in ("if", "while", "for", "switch", "return", "sizeof") or "..." in params:
            continue
        plist = [] if params.strip() in ("", "void") else split_args(params)
        def_params[name] = [re.sub(r"\b(?:const|volatile|struct)\b", "", x).strip().split()[0] if x.strip() else "" for x in plist]
        fdefs[name] = (rel, [param_kind(x) for x in plist])
takes_cb = {}  # callee -> {argument index: typedef name}
for name, types in def_params.items():
    idx = {i: t for i, t in enumerate(types) if t in fptypes}
    if idx:
        takes_cb[name] = idx
if takes_cb:
    callpat = re.compile(r"(?<![\w.>])(" + "|".join(map(re.escape, sorted(takes_cb, key=len, reverse=True))) + r")\s*\(")
    for rel, text in texts.items():
        if not rel.endswith(".c"):
            continue
        for cm in callpat.finditer(text):
            callee = cm[1]
            depth, j = 1, cm.end()
            while depth and j < len(text):
                depth += (text[j] == "(") - (text[j] == ")")
                j += 1
            args = split_args(text[cm.end():j - 1])
            for i, tname in takes_cb[callee].items():
                if i >= len(args):
                    continue
                fn = re.sub(r"^\(\s*[\w\s\*]+\)\s*", "", args[i].strip()).lstrip("&").strip()
                if fn not in fdefs:
                    continue
                frel, fk = fdefs[fn]
                want = fptypes[tname]
                for k, (a, b) in enumerate(zip(want, fk)):
                    if a and b and ("float" in (a.split(":")[0], b.split(":")[0])) and a.split(":")[0] != b.split(":")[0]:
                        line = text.count("\n", 0, cm.start()) + 1
                        report("callback-type", frel, f"{fn}:{k + 1}",
                               f"{rel}:{line}: {fn} passed to {callee} as a {tname}, whose parameter {k + 1} is "
                               f"{a.split(':')[1]}; {fn} takes {b.split(':')[1]} ({frel})")
                        break

# --- placement ---------------------------------------------------------------
if fixed and os.path.exists(wii_elf):
    ranges = [tuple(int(x, 16) for x in r.split("-")) for r in fixed.split(",")]
    wii = {}
    for addr, size, kind, ndx, name in parse_syms(readelf(["-s", "-W"], wii_elf)):
        if kind == "OBJECT":
            wii[name] = addr
    game_vars = set()
    for f in sources:
        rel = os.path.relpath(f, decomp)
        o = os.path.join(decomp, "build", rel[:-2] + ".o")
        if os.path.exists(o):
            game_vars.update(n for _, _, k, _, n in parse_syms(readelf(["-s", "-W"], o)) if k == "OBJECT")
    count = collections.Counter(name for *_, name in n64_syms)
    for addr, size, kind, ndx, name in n64_syms:
        if kind != "OBJECT" or size == 0 or not any(lo <= addr < hi for lo, hi in ranges):
            continue
        if name not in game_vars or count[name] > 1:
            continue
        if name in wii and wii[name] != addr:
            report("placement", "-", name, f"{name}: 0x{addr:08x} on the N64, 0x{wii[name]:08x} in the Wii build")
elif fixed:
    print(f"(placement check skipped: build {wii_elf} first)")

# --- endless loops in the Wii build ----------------------------------------------
if os.path.exists(wii_elf):
    game_funcs = {name for _, _, kind, _, name in n64_syms if kind == "FUNC"} or set(defs)
    dis = subprocess.run(["powerpc-eabi-objdump", "-d", "--no-show-raw-insn", wii_elf],
                         capture_output=True, text=True).stdout
    func, insns = None, []
    def scan(func, insns):
        for i, (addr, op, args) in enumerate(insns):
            if op != "b":
                continue
            m = re.match(r"([0-9a-f]+)", args)
            target = int(m[1], 16) if m else None
            if target is None or target >= addr or target < insns[0][0]:
                continue  # forward, `b .` (an intentional while (1);), or a tail call
            body = [ins for ins in insns if target <= ins[0] < addr]
            def leaves(o, a):
                if o == "b":  # a jump out of the loop is an exit
                    t = re.match(r"([0-9a-f]+)", a)
                    return t is None or not (target <= int(t[1], 16) <= addr)
                return o.startswith(("b", "sc", "trap", "tw"))  # calls, returns, conditional branches
            if all(o == "b" for _, o, _ in body):
                continue  # only jumps to an intentional `while (1);` just before
            if body and not any(leaves(o, a) for _, o, a in body):
                report("endless-loop", "-", func, f"{func}: the loop at 0x{target:08x}-0x{addr:08x} never ends")
                return
    for line in dis.splitlines():
        m = re.match(r"^([0-9a-f]+) <([^>]+)>:", line)
        if m:
            if func in game_funcs:
                scan(func, insns)
            func, insns = m[2], []
            continue
        m = re.match(r"^\s*([0-9a-f]+):\s+(\S+)\s*(.*)", line)
        if m:
            insns.append((int(m[1], 16), m[2], m[3]))
    if func in game_funcs:
        scan(func, insns)


# --- two-names -----------------------------------------------------------------
data_addr = {}  # base name (the part before "__") -> N64 address, if only one
func_names = set()
for line in readelf(["-s", "-W"], n64_elf).splitlines():
    p = line.split()
    if len(p) < 8 or not re.match(r"[0-9a-f]{8}$", p[1]):
        continue
    a = int(p[1], 16)
    base = p[7].split("__")[0]
    if p[3] == "FUNC":
        func_names.add(base)
    elif p[3] in ("OBJECT", "NOTYPE") and 0x80000000 <= a < 0x80800000:
        data_addr.setdefault(base, set()).add(a)
data_addr = {k: min(v) for k, v in data_addr.items() if len(v) == 1 and k not in func_names}

def num(t):
    return int(t, 0) if not re.fullmatch(r"[0-9A-Fa-f]+", t) or t.isdigit() else int(t, 16)

def split_funcs(text):
    """Top-level function bodies: name -> body text."""
    out, depth, start, name = {}, 0, 0, None
    for m in re.finditer(r"[{}]", text):
        if m[0] == "{":
            if depth == 0:
                head = text[max(0, m.start() - 400):m.start()]
                # the declaration just before the brace: after the last ; or }
                # and after any preprocessor line
                head = re.split(r"[;}]|\n\s*#[^\n]*", head)[-1]
                h = re.search(r"\b([A-Za-z_]\w*)\s*\(", head)
                name, start = (h[1] if h else None), m.end()
            depth += 1
        else:
            depth -= 1
            if depth == 0 and name and name not in ("if", "for", "while", "switch"):
                out[name] = text[start:m.start()]
    return out

WRITE = r"\s*(?:[-+*/|&^]?=(?!=)|\+\+|--)"
for f in sources:
    text = "".join(wii_lines(f))
    text = re.sub(r"/\*.*?\*/|//[^\n]*", " ", text, flags=re.S)
    funcs = split_funcs(text)
    if not funcs:
        continue
    # A name the Wii build #defines as an expression (`#define D_8008D54C
    # ((u8 *)&gMainWork + 0x429C)`) is no longer a variable of its own.
    as_expr = {n for n, body in re.findall(r"#\s*define\s+(\w+)[ \t]+([^\n]+)", text)
               if not re.fullmatch(r"\w+\s*", body)}
    # Pointers: name[k], name->x and (name + k) reach what they point to.
    pointers = set(re.findall(r"\*\s*(\w+)\s*(?:=[^;]*)?;", text))
    # Arrays: (name + k) is an address only for these (or &name + k).
    arrays = set(re.findall(r"\b(\w+)\s*\[[^\]]*\]\s*(?:=|;)", text))
    def accesses(body):
        acc = []  # (address, name, how, write)
        for name in set(re.findall(r"\b[A-Za-z_]\w*\b", body)):
            if name in as_expr:
                continue
            if name in data_addr:
                a = data_addr[name]
            elif re.fullmatch(r"D_80[0-7][0-9A-F]{5}", name) and name not in func_names:
                a = int(name[2:], 16)
            else:
                continue
            n = re.escape(name)
            pats = [(r"\b" + n + r"\s*\.\s*unk_?([0-9A-Fa-f]+)\b", 16, "{}.unk{}"),
                    (r"\b" + n + r"\s*\[\s*(0x[0-9A-Fa-f]+|\d+)\s*\]", 0, "{}[{}]"),
                    ((r"" if name in arrays else r"&\s*") + r"\b" + n + r"\s*\+\s*(0x[0-9A-Fa-f]+|\d+)\s*\)", 0, "({} + {})"),
                    (r"\b" + n + r"\b(?!\s*(?:\.|->|\[|\+))", None, "{}")]
            if name in pointers:
                pats = pats[3:]
            for pat, base, fmt in pats:
                for m in re.finditer(pat, body):
                    o = int(m[1], base) if base is not None else 0
                    w = bool(re.match(WRITE, body[m.end():]))
                    if base == 0 and fmt.startswith("("):
                        w = bool(re.search(r"\*\s*\([^()]*\)\s*\($", body[max(0, m.start() - 40):m.start()])) and bool(re.match(r"\s*\)" + WRITE, body[m.end() - 1:]))
                    acc.append((a + o, name, fmt.format(name, m[1]) if base is not None else name, w))
        return acc
    acc = {fn: accesses(b) for fn, b in funcs.items()}
    calls = {fn: set(re.findall(r"\b(\w+)\s*\(", b)) & set(funcs) for fn, b in funcs.items()}
    seen = set()
    for fn in funcs:
        reach, todo = {fn}, [fn]  # it and the same-file functions it calls (GCC may inline them)
        while todo:
            for c in calls[todo.pop()]:
                if c not in reach:
                    reach.add(c); todo.append(c)
        by = collections.defaultdict(list)
        for g in reach:
            for a, name, how, w in acc[g]:
                by[a].append((name, how, w, g))
        for a, lst in by.items():
            names = {n for n, _, _, _ in lst}
            if len(names) < 2 or not any(w for _, _, w, _ in lst):
                continue
            if all(h == n for n, h, _, _ in lst):
                continue  # only the bare names: two names at one address, report once below
            key = (a, frozenset(names))
            if key in seen:
                continue
            seen.add(key)
            ways = sorted({h + (" (written)" if w else "") + ("" if g == fn else f" in {g}") for n, h, w, g in lst})
            report("two-names", os.path.relpath(f, decomp), f"{fn}:" + "/".join(sorted(names)),
                   f"{os.path.relpath(f, decomp)}: {fn}: 0x{a:08x} is {', '.join(ways)}")

# --- result --------------------------------------------------------------------
new = [r for r in reports if (r[0], r[1], r[2]) not in reviewed]
for check in ("overlay-call", "dropped-arg", "arg-order", "arg-count", "param-type", "callback-type", "no-return", "stack-varargs", "local-addr", "short-array", "small-local", "placement", "endless-loop", "two-names"):
    items = [r for r in new if r[0] == check]
    if items:
        print(f"== {check}: {len(items)}")
        for _, file, sym, msg in items:
            print(f"  {msg}\n      [{check} {file} {sym}]")
print(f"{len(new)} to look at, {len(reports) - len(new)} already reviewed "
      f"({len(overlay)} overlay sections, {len(sources)} source files)")
sys.exit(1 if new else 0)
