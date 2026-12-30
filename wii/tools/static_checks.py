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
                 Calls through an unprototyped declaration, f(), or of a
                 function not declared at all are counted one by one.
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

  loop-option    The game's Makefile lacks -fno-aggressive-loop-optimizations.
  wrap-option    The game's Makefile lacks -fwrapv.
                 Without it GCC takes an array's declared size for the most
                 its loops can count to, and works out the function's result
                 from that. Harvest Moon 64's rucksack loops run to 9 over an
                 array of 8: storeTool became "return 1", so nothing bought in
                 a shop was ever stored. (wii/tools/shrunk_check.py finds
                 functions this has happened to.)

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

  return-type    A function that callers declare to return u8/s8/u16/s16 while
                 its definition returns 32 bits (or the other sign, or
                 nothing). The original's callers masked the value; GCC on
                 the Wii takes it that the function has (BattleTanx's
                 next_random_u32 under the name next_random_u16: every
                 `next_random_u16() * range / 65535` was garbage). Fix:
                 `include ../narrow.mk` in the game's Makefile
                 (narrow_calls.py cuts these at each call, and arguments of
                 functions that take less than callers declare). For a
                 function that returns nothing the original used what was
                 left in the register: usually the result of the last
                 function it called, which the Wii's code leaves there too;
                 an empty one gave whatever the caller had there (Tony
                 Hawk's func_800964F8: 13).

  lost-result    The same through a cast, `((s32 (*)(void))f)()`, with f defined
                 void. In the same file GCC puts f in line and the value is
                 gone: Hot Wheels' Save_NewId gave every driver and every
                 save the number 0. Fix: a function that returns it, under
                 TARGET_WII.

  struct-pointer A function that takes a struct or union by value and is reached
                 through a pointer whose declaration takes something else
                 there, or that has no declared type to compare (void *, a
                 table of words, an argument of a registering function). The
                 N64 passes a small struct in the same registers as a pointer
                 or as separate floats; on the Wii it goes as the address of a
                 copy. Hybrid Heaven's obj004Main, which the object system
                 calls with a list, took it as a struct holding the list: each
                 room's haze went to the wrong part. Hot Wheels passed three
                 floats where Track_SetLinkTransform takes a Vec3f. Fix: the
                 type the callers pass, under TARGET_WII.

  struct-arg     A struct passed by value on one side and numbers or a pointer
                 on the other. The N64 passes a struct's members in the
                 argument registers, the Wii the address of a copy
                 (BattleTanx's spinning markers got an address for x and
                 leftovers for y and z). Also a struct of 8 bytes or less as
                 a result, which the Wii returns in registers. Fix: declare
                 the function as it is defined, under TARGET_WII.

  no-return      A function with a return type but no return statement.
                 The original left the value it wanted in v0 from a call or a
                 computation just before; GCC on the Wii returns whatever r3
                 holds (a game's
                 volume getter returned nothing: its music played at volume 0).
                 Fix: return the value under TARGET_WII.

  stack-varargs  A function taking `...` that reads its extra arguments
                 through the address of a parameter, e.g. ap = (char *)&count
                 + 4, a home-made va_start of that form, or
                 __builtin_next_arg. MIPS callers left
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

  block-addr     The address of a variable declared in an inner block, kept in
                 something that outlives the block. The N64's stack still had
                 the values; GCC gives the place to another variable, or never
                 writes them at all: Pilotwings 64's reverb, eight sections
                 listed in an array inside an if, was read as all zeros. Fix:
                 make the variable static under TARGET_WII. (GCC's own
                 -Wdangling-pointer says nothing if a call follows.)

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
                 Also a variable that starts in the middle of another.
                 Fix: use one name under TARGET_WII.

  side-by-side   A local variable's address goes to a function while the local
                 declared after it, of the same type, is only ever written
                 (the function was meant to read both) or only ever read (it
                 was meant to fill both): variables the N64 build had side by
                 side, a vector in three pieces. GCC puts them where it likes:
                 Snowboard Kids 2 started its rising puffs at two coordinates
                 of rubbish, Wheel of Fortune's clock lost its fractions.
                 Locals named by their place (sp18) are in order in games
                 whose Makefile runs sp_frame.py: not reported there. Fix: an
                 array under TARGET_WII.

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
base = os.path.join(decomp, conf.get("sources", ""))  # a decomp may keep src/ and include/ in a folder (Donald Duck: matching/)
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
        parts = re.split(r"(?:^|\s)#", line)[0].split()
        if len(parts) >= 3:
            reviewed.add(tuple(parts[:3]))

# Calls whose missing arguments are added at build time (Hybrid Heaven's
# argfix.txt, hh_fix.py).
argfixed = set()
apath = os.path.join(gdir, "argfix.txt")
if os.path.exists(apath):
    for line in open(apath):
        m = re.match(r"(\S+):(\d+) (\w+):", line)
        if m:
            argfixed.add((m[1], int(m[2]), m[3]))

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

def condition(expr):
    """What an #if expression comes to in the Wii build: True, False, or None
    where it hangs on a macro neither the Makefile nor this script knows.
    TARGET_PORT is another port's (Turok 2's decomp has one for the PC)."""
    def known(name):
        return True if name in defined else False if name == "TARGET_PORT" else None
    e = re.sub(r"/\*.*?\*/|/\*.*$|//.*$", " ", expr).strip()
    def either(e):
        found = [both(x) for x in e.split("||")]
        return True if True in found else None if None in found else False
    def both(e):
        found = [one(x.strip()) for x in e.split("&&")]
        return False if False in found else None if None in found else True
    def one(e):
        m = re.fullmatch(r"(!?)\s*defined\s*\(?\s*(\w+)\s*\)?", e)
        if m:
            v = known(m[2])
        else:
            m = re.fullmatch(r"(!?)\s*(\w+)", e)
            if not m:
                return None
            v = m[2] not in ("0", "0x0") if m[2].isdigit() else defined[m[2]] not in ("0", "0x0") if m[2] in defined else known(m[2])
        return v if v is None or not m[1] else not v
    return None if re.search(r"[()]", re.sub(r"defined\s*\(\s*\w+\s*\)", "", e)) else either(e)

def wii_lines(path):
    """The file's lines, with the branch the Wii build does not compile
    blanked out, for #if, #ifdef, #ifndef and #elif of macros the Makefile
    defines (TARGET_WII: the port's own fixes; AVOID_UB and the like)."""
    out, stack = [], []  # stack entries: [this branch compiled?, one before it was?], None: not known
    for line in open(path, errors="replace"):
        t = line.strip()
        m = re.match(r"#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)", t)
        if m and m[1] in ("ifdef", "ifndef", "if"):
            name = re.match(r"\s*(\w+)", m[2])
            v = condition(m[2]) if m[1] == "if" else condition(("!" if m[1] == "ifndef" else "") + f"defined({name[1]})") if name else None
            stack.append([v, v])
        elif m and stack and m[1] in ("elif", "else"):
            before = stack[-1][1]
            v = True if m[1] == "else" else condition(m[2])
            now = False if before is True or v is False else None if before is None or v is None else True
            stack[-1] = [now, True if before is True or now is True else None if None in (before, now) else False]
        elif m and stack and m[1] == "endif":
            stack.pop()
        out.append("\n" if any(x[0] is False for x in stack) else line)
    return out

sources = sorted(glob.glob(os.path.join(base, "src", "**", "*.c"), recursive=True))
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
headers = glob.glob(os.path.join(base, "include", "**", "*.h"), recursive=True) + \
          glob.glob(os.path.join(base, "src", "**", "*.h"), recursive=True)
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
        short_calls = 0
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
                # Every call: each is named by its number in the file, so that a
                # review or a fix of one does not hide the others (until
                # 2026-12-26 only the first was reported).
                short_calls += 1
                line = t.count("\n", 0, c.start()) + 1
                if (drel, line, name) in argfixed:
                    continue
                report("arg-count", drel, name + (f"#{short_calls}" if short_calls > 1 else ""),
                       f"{drel}:{line}: {name} declared () and called with {k} argument(s); defined with {n} in {rel}")

# Calls of a function the file does not declare at all: GCC takes any number
# of arguments there too (Banjo-Kazooie's commonParticle_markerDrawFunction
# draws with func_8033F7F0(index), which takes three more: they were still in
# the registers from its own caller, on the Wii as long as GCC happened not
# to use those). With a prototype in sight GCC refuses such a call, so
# only names it cannot have seen one for are left; a macro's arguments and a
# static function of the same name in another file are left out.
macros = set()
least = {}  # name -> parameters; a decomp of several versions of a game has several definitions, the least counts
for rel, t in decl_text.items():
    macros.update(re.findall(r"^[ \t]*#[ \t]*define[ \t]+(\w+)\(", t, re.M))
    # a name that stands for several arguments
    macros.update(re.findall(r"^[ \t]*#[ \t]*define[ \t]+(\w+)[ \t]+(?!\()[^\n]*,", t, re.M))
    for m in re.finditer(r"^[A-Za-z_][\w \t\*]*?\b(\w+)[ \t]*\(([^;{}()#]*)\)\s*(?:\{|#[^\n]*\n)", t, re.M):
        if m[1] in defs:
            least[m[1]] = min(nparams(m[2]), least.get(m[1], defs[m[1]][0]))
for rel, t in sorted(decl_text.items()):
    if not rel.endswith((".c", ".cpp")):
        continue
    seen_short = collections.Counter()
    t = re.sub(r'"(?:[^"\\\n]|\\.)*"', lambda m: '"' + " " * (len(m[0]) - 2) + '"', t)  # names in messages
    depth, body, declared = 0, [], set()  # calls are inside braces; outside, a name with parameters is declared
    for c in re.finditer(r"[{}]|(?<![\w.>])(\w+)\s*\(", t):
        if c[0] == "{":
            depth += 1
        elif c[0] == "}":
            depth = max(depth - 1, 0)
        elif c[1] not in defs or c[1] in macros:
            continue
        elif depth:
            body.append(c)
        elif t[c.end():c.end() + 80].lstrip()[:1] != ")":
            declared.add(c[1])
    for c in body:
        name = c[1]
        if defs[name][0] == 0 or name in declared or rel in unspec.get(name, ()):
            continue
        n = least.get(name, defs[name][0])
        i = c.end()
        depth = 1
        while depth and i < len(t):
            depth += (t[i] == "(") - (t[i] == ")")
            i += 1
        args = t[c.end():i - 1].strip()
        k = 0 if not args else nparams(args)
        if k >= n or "#" in args or any(w in macros for w in re.findall(r"\w+", args)):
            continue
        seen_short[name] += 1
        line = t.count("\n", 0, c.start()) + 1
        if (rel, line, name) in argfixed:
            continue
        report("arg-count", rel, name + (f"#{seen_short[name]}" if seen_short[name] > 1 else ""),
               f"{rel}:{line}: {name} called with {k} argument(s) and not declared; defined with {n} in {defs[name][1]}")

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
        uses_next = re.search(r"\b__builtin_next_arg\s*\(", body)  # the stack's address on MIPS only (Donald Duck's format_string)
        walked = [q for q in params if re.search(r"&\s*" + re.escape(q) + r"\b(?!\s*(->|\[|\.))", body)]
        if walked or uses_home or uses_next:
            line = text.count("\n", 0, m.start()) + 1
            how = f"&{walked[0]}" if walked else "a home-made va_start" if uses_home else "__builtin_next_arg"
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

# --- side-by-side --------------------------------------------------------------
side_def = re.compile(r"^[A-Za-z_][^;\n{}]*?\b(\w+)\s*\([^;{}]*\)\s*\{", re.M)
side_decl = re.compile(r"^[ \t]+((?:(?:volatile|register)\s+)*(?:[us](?:8|16|32)|f32|f64|float|double|(?:unsigned\s+)?(?:int|short|long|char)))"
                       r"\s+([^;()\[\]{}]*?);", re.M)
side_frame = "sp_frame.py" in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", game, "Makefile")).read()
for rel, text in texts.items():
    if not rel.endswith((".c", ".cpp")):
        continue
    for m in side_def.finditer(text):
        depth, i = 1, m.end()
        while depth and i < len(text):
            depth += (text[i] == "{") - (text[i] == "}")
            i += 1
        body = text[m.end():i - 1]
        names = []
        for d in side_decl.finditer(body):
            kind = re.sub(r"volatile|register|\s", "", d[1])
            for v in d[2].split(","):
                n = v.split("=")[0].strip()
                if re.fullmatch(r"\w+", n):
                    names.append((kind, n, d.end(), "=" in v))
        for (k1, a, end, _), (k2, b, end2, init) in zip(names, names[1:]):
            if k1 != k2 or init or re.search("pad|unused", b) or (side_frame and re.fullmatch(r"sp[0-9A-Fa-f]+", b)):
                continue
            # (a cast to an integer around the address: the Elmo games)
            call = re.search(r"\w\s*\((?:[^;{}]*[,(])?\s*(?:\([^()]*\)\s*)*&\s*" + a + r"\b(?!\s*[\[.\-])", body[end:])
            uses = [(body[u.end():], body[:u.start()].rstrip()) for u in re.finditer(r"(?<![\w.>])" + b + r"\b", body) if u.start() >= end2]
            if not call or not uses:
                continue
            sets = [bool(re.match(r"\s*=[^=]", after)) for after, _ in uses]
            if any(re.match(r"\s*(?:(?:[-+*/|&^]|<<|>>)=[^=]|\+\+|--)", after) or before.endswith(("++", "--")) or
                   (before.endswith("&") and not before.endswith("&&")) for after, before in uses):
                continue
            if all(sets) or not any(sets):
                line = text.count("\n", 0, m.end() + end + call.start()) + 1
                report("side-by-side", rel, f"{m[1]}:{a}/{b}", f"{rel}:{line}: {m[1]}() passes &{a}; {b}, declared after it, is only {'written' if all(sets) else 'read'}")

# --- param-type ----------------------------------------------------------------
NARROW = {"u8", "s8", "u16", "s16", "char", "short", "unsigned char", "signed char",
          "unsigned short", "signed short", "short int", "unsigned short int"}
WIDE = {"s32", "u32", "int", "unsigned", "unsigned int", "signed int", "long", "unsigned long", "signed", "uintptr_t", "intptr_t"}
FLOAT = {"f32", "float"}
LONG = {"u64", "s64", "OSTime", "long long", "unsigned long long", "signed long long", "long long int", "unsigned long long int"}
# Also `T (*name(params))[N]`, a function returning a pointer to an array
# (Tony Hawk's Pro Skater's matrix rotations: missed, their float angle went
# unreported and unconverted).
sig = re.compile(r"(?:^|[;}])\s*((?:extern\s+|static\s+|inline\s+|const\s+)*[A-Za-z_][\w\s\*]*?)(?:\(\s*\*\s*)?\b(\w+)\s*\(([^;{}()]*(?:\([^()]*\)[^;{}()]*)*)\)\s*"
                 r"(?:\)\s*(?:\[[^\]]*\]\s*)+)?(?:__asm__\s*\(\s*\"(\w+)\"\s*\))?\s*([;{])", re.M)
# Definitions in the old style, `s32 f(a, b) T *a; s32 b; {`, as sig reads them
# (Hybrid Heaven's objIsPlayerNear: its float distance went unreported).
OLDSTYLE = re.compile(r"(\b\w+\s*\()\s*([A-Za-z_]\w*(?:\s*,\s*[A-Za-z_]\w*)*)\s*\)\s*"
                      r"((?:(?!return\b|goto\b)[A-Za-z_][^;{}()=]*;\s*)+)\{")
def new_style(m):
    types = {}
    for decl in m[3].split(";"):
        first, *more = decl.split(",")
        got = re.match(r"\s*(.*?)([\s\*]+)(\w+)\s*((?:\[[^\]]*\]\s*)*)$", first, re.S)
        if got:
            types[got[3]] = first.strip()
            for d in more:
                types[re.sub(r"\[.*|\W", "", d.strip())] = f"{got[1]} {d.strip()}"
    params = [p.strip() for p in m[2].split(",")]
    if not types or any(p not in params for p in types):
        return m[0]
    return m[1] + ", ".join(types.get(p, "int " + p) for p in params) + ") {"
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
    if typ in LONG:
        return "long:" + typ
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
    for m in sig.finditer(OLDSTYLE.sub(new_style, text)):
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
libm = []  # (file, match), for the results below
for h in sorted(glob.glob(os.path.join(decomp, "**", "PR", "*.h"), recursive=True)):
    hrel = os.path.relpath(h, decomp)
    htext = re.sub(r"/\*.*?\*/", lambda m: "\n" * m[0].count("\n"), open(h, errors="replace").read(), flags=re.S)
    htext = re.sub(r"//[^\n]*", "", htext)
    for m in sig.finditer(htext):
        name, params, end = m[2], m[3], m[5]
        if end != ";" or name in ("if", "while", "for", "switch", "return", "sizeof") or "..." in params:
            continue
        plist = [] if params.strip() in ("", "void") else split_args(params)
        libm.append((hrel, m))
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

# 64 bits against 32: two registers against one (one for both in the N64's
# assembly and its GCC's code; IDO's C takes two as well).
# Against every definition, those in wii/<game>/ and the runtime too: a function
# the port wrote itself often stands beside the decomp's, and some decomps have no
# libultra headers.
own = collections.defaultdict(list)
ownm = []  # (file, match), for the results below
for f in sorted(glob.glob(os.path.join(gdir, "*.c")) + glob.glob(os.path.join(root, "wii", "n64rt", "*.c"))):
    text = re.sub(r"/\*.*?\*/|//[^\n]*", "", open(f, errors="replace").read(), flags=re.S)
    for m in sig.finditer(text):
        if m[5] == "{" and m[2] not in ("if", "while", "for", "switch", "return", "sizeof") and "..." not in m[3]:
            plist = [] if m[3].strip() in ("", "void") else split_args(m[3])
            ownm.append((os.path.relpath(f, root), m))
            own[m[4] or m[2]].append((True, os.path.relpath(f, root), [param_kind(x) for x in plist], m[2]))
# Registers, not places in the list: (context, unused, s64) and (context, s64)
# put the number into the same pair (64 bits begin at an even one, on both).
def registers(kinds):
    out, n = {}, 0  # first register -> (place in the list, 64 bits?)
    for i, k in enumerate(kinds):
        c = (k or "").split(":")[0]
        if c == "float":
            continue
        n += n % 2 if c == "long" else 0
        out[n] = (i, c == "long")
        n += 2 if c == "long" else 1
    return out
for key, entries in sorted(psigs.items()):
    seen = set()
    for _, drel, dk, _ in [e for e in entries if e[0]] + own.get(key, []) + ([libsigs[key]] if key in libsigs else []):
        for is_def, rel, kinds, name in entries:
            da, db = registers(dk), registers(kinds)
            for n in sorted(set(da) & set(db)):
                i = db[n][0]
                a, b = dk[da[n][0]], kinds[i]
                if a and b and not is_def and da[n][1] != db[n][1] and (rel, i) not in seen:
                    seen.add((rel, i))
                    report("param-type", rel, f"{key}:{i + 1}",
                           f"{key} parameter {i + 1}: {a.split(':')[1]} in the definition ({drel}), {b.split(':')[1]} in {rel}: one takes two registers, the other one")

# --- return-type ---------------------------------------------------------------
# Callers that declare a function to return 8 or 16 bits where the definition
# returns 32 (or 16 of the other sign), or nothing at all.
def ret_kind(r):
    r = " ".join(w for w in r.replace("*", " * ").split() if w not in ("extern", "static", "inline", "const", "volatile", "register", "__inline__", "INLINE"))
    if "*" in r:
        return "wide:pointer"
    return "narrow:" + r if r in NARROW else "wide:" + r if r in WIDE else "float:" + r if r in FLOAT else "void:" if r == "void" else "long:" + r if r in LONG else None
ownret, libret = collections.defaultdict(list), collections.defaultdict(list)
for table, found in ((ownret, ownm), (libret, libm)):
    for f, m in found:
        table[m[4] or m[2]].append((f, ret_kind(m[1] + ("*" if re.search(r"\(\s*\*\s*" + m[2] + r"\s*\(", m[0]) else ""))))
rsigs = collections.defaultdict(list)  # key -> [(is_def, rel, kind, name as written)]
statics = collections.defaultdict(set)  # rel -> functions of its own
for rel, text in texts.items():
    labels, found = {}, []
    for m in sig.finditer(OLDSTYLE.sub(new_style, text)):
        if m[2] in ("if", "while", "for", "switch", "return", "sizeof") or re.search(r"\b(return|else|typedef|case|goto)\b", m[1]):
            continue
        if m[4]:
            labels[m[2]] = m[4]
        if re.search(r"\bstatic\b", m[1]):
            statics[rel].add(m[2])
        found.append((m[1] + ("*" if re.search(r"\(\s*\*\s*" + m[2] + r"\s*\(", m[0]) else ""), m[2], m[4], m[5]))
    for typ, name, label, end in found:
        rsigs[label or labels.get(name, name)].append((end == "{", rel, ret_kind(typ), name))
cuts_narrow = "narrow.mk" in open(os.path.join(gdir, "Makefile")).read()
SAME = {"unsigned char": "u8", "signed char": "s8", "char": "s8", "unsigned short": "u16", "unsigned short int": "u16", "short": "s16", "short int": "s16", "signed short": "s16"}
for key, entries in sorted(rsigs.items()):
    defs_ = [e for e in entries if e[0]]
    if len(defs_) != 1 or not defs_[0][2]:
        continue
    _, drel, dk, _ = defs_[0]
    da, db = dk.split(":")
    for is_def, rel, kind, name in entries:
        if is_def or not kind or name in statics[rel] or (rel, name) in wrapped:
            continue
        ca, cb = kind.split(":")
        if "long" in (ca, da):
            continue  # below
        if ca == "void" or ca == da and SAME.get(cb, cb) == SAME.get(db, db) or ca == da != "narrow":
            continue
        if ca == "wide" and da == "narrow":
            continue
        if cuts_narrow and "narrow" in (ca, da) and da not in ("void", "float") and ca != "float":
            continue  # narrow_calls.py cuts it at the call
        if not re.search(r"(?<![;}])[^;{}\n]*[=(,&|!<>+\-*/%?:]\s*(?:\([^()]*\)\s*)?" + re.escape(name) + r"\s*\(|return\s+[^;]*\b" + re.escape(name) + r"\s*\(", texts[rel]):
            continue  # its value is never used
        report("return-type", rel, key, f"{rel}: {name} is declared to return {cb or ca}, but {drel} returns {db or da}: "
               + ("the caller takes whatever is left in the register" if da in ("void", "float") or ca == "float" else "the original's callers cut the value down themselves, GCC on the Wii takes it as it comes"))

# A 64-bit result taken for 32 bits is its upper half here, and the other way
# round a value goes into the upper half. The port's own files and libultra's
# prototypes count as definitions too, as for the parameters.
for key, entries in sorted(rsigs.items()):
    seen = set()
    for drel, dk in [(e[1], e[2]) for e in entries if e[0]] + ownret.get(key, []) + libret.get(key, []):
        for is_def, rel, kind, name in entries:
            if is_def or not dk or not kind or rel in seen or name in statics[rel]:
                continue
            (da, db), (ca, cb) = dk.split(":"), kind.split(":")
            if (da == "long") != (ca == "long") and "void" not in (da, ca):
                seen.add(rel)
                report("return-type", rel, key, f"{rel}: {name} is declared to return {cb}, but {drel} returns {db}: one uses two registers, the other one")

# --- struct-arg ----------------------------------------------------------------
# A struct passed by value travels in the argument registers on the N64, so a
# caller may declare a function with a struct and its definition take three
# numbers (BattleTanx's set_yaw_transform), or the other way round. The Wii
# passes the address of a copy: one register, and the function reads whatever
# lies in the others. The function check cannot see it (its C is built for
# MIPS). A struct of 8 bytes or less comes back in registers on the Wii, a
# larger one through a hidden pointer as on the N64.
BASIC = {"f64": 8, "double": 8, "s64": 8, "u64": 8, "f32": 4, "float": 4, "bool": 1}
def body_size(body):
    """The size of a struct of plain numbers; None where it has anything else."""
    n = 0
    for d in body.split(";"):
        d = re.sub(r"\b(?:const|volatile|signed|unsigned)\b(?=\s+\w+\s+\w)", "", d).strip()
        if not d:
            continue
        m = re.fullmatch(r"(\w+)([\s\*]+)(\w+(?:\s*\[\s*\w+\s*\])*(?:\s*,\s*\**\s*\w+(?:\s*\[\s*\w+\s*\])*)*)", d)
        one = 4 if m and "*" in m[2] else m and (BASIC.get(m[1]) or (4 if m[1] in WIDE else (1 if "8" in m[1] or "char" in m[1] else 2) if m[1] in NARROW else None))
        if not one:
            return None
        for v in m[3].split(","):
            count = 1
            for a in re.findall(r"\[\s*(\w+)\s*\]", v):
                if not re.fullmatch(r"0[xX][0-9a-fA-F]+|\d+", a):
                    return None
                count *= int(a, 0)
            n = (n + one - 1) // one * one + one * count
    return n
def typedefs(text):
    """name -> size of a struct (0: not known), or None for any other type."""
    out = {}
    for m in re.finditer(r"\b(typedef\s+)?(struct|union|enum)\b\s*(\w+)?\s*(?:__attribute__\s*\(\(.*?\)\)\s*)?\{", text):
        depth, i = 1, m.end()
        while depth and i < len(text):
            depth += (text[i] == "{") - (text[i] == "}")
            i += 1
        size = None if m[2] == "enum" else (body_size(text[m.end():i - 1]) or 0) if m[2] == "struct" else 0
        if m[3]:
            out[m[2] + " " + m[3]] = size
        name = m[1] and re.match(r"\s*(?:__attribute__\s*\(\(.*?\)\)\s*)?(\w+)\s*([;,\[])", text[i:i + 200])
        if name:
            out[name[1]] = size if name[2] != "[" else None
    for m in re.finditer(r"\btypedef\s+((?:struct\s+|union\s+)?\w+)\s+(\w+)\s*(\[[^;]*)?;", text):
        if m[3]:
            out[m[2]] = None
        elif m[1] in out:
            out[m[2]] = out[m[1]]
        elif m[1].startswith(("struct", "union")):
            out[m[2]] = 0
        elif m[1] in NARROW | WIDE | FLOAT | LONG:
            out[m[2]] = None
    return out
types_all = {}
types_of = {}
for f in sorted(glob.glob(os.path.join(decomp, "**", "*.h"), recursive=True)):
    for k, v in typedefs(re.sub(r"/\*.*?\*/|//[^\n]*", "", open(f, errors="replace").read(), flags=re.S)).items():
        types_all.setdefault(k, v)
for rel, text in texts.items():
    types_of[rel] = typedefs(text)
def struct_kind(p, rel, bare=False):
    """("struct", size), ("one", type) for anything in one register, ("two",) for 64 bits, None: not known."""
    p = " ".join(w for w in p.split() if w not in ("const", "volatile", "register", "extern", "static", "inline", "INLINE", "__inline__"))
    if not p or p in ("void", "..."):
        return None
    if re.search(r"[*\[(&]", p):
        return ("one", "a pointer")
    words = p.split()
    typ = " ".join(words[:2]) if words[0] in ("struct", "union") else p if bare or len(words) == 1 else " ".join(words[:-1])
    size = types_of[rel].get(typ, types_all.get(typ, "none"))
    if typ in LONG or typ in ("f64", "double"):
        return ("two", typ)
    if typ in NARROW | WIDE | FLOAT:
        return ("one", typ)
    if typ in types_of[rel] or typ in types_all:
        return ("struct", size, typ) if size is not None else ("one", typ)
    return ("struct", 0, typ) if words[0] in ("struct", "union") else None
struct_sigs = collections.defaultdict(list)
for rel, text in texts.items():
    text = OLDSTYLE.sub(new_style, text)
    # Names a file changes: `#define Sound__Play Sound__Play_f3`.
    renames = collections.defaultdict(list)
    for m in re.finditer(r"(?m)^[ \t]*#[ \t]*(?:undef[ \t]+(\w+)|define[ \t]+(\w+)[ \t]+(\w+)[ \t]*$)", text):
        renames[m[2] or m[1]].append((m.start(), m[3]))
    labels, found = {}, []
    for m in sig.finditer(text):
        if m[2] in ("if", "while", "for", "switch", "return", "sizeof") or re.search(r"\b(return|else|typedef|case|goto)\b", m[1]):
            continue
        now = [new for at, new in renames.get(m[2], ()) if at < m.start(2)]
        name = now[-1] if now and now[-1] else m[2]
        if m[4]:
            labels[name] = m[4]
        plist = [] if m[3].strip() in ("", "void") else split_args(m[3])
        ret = "*" if re.search(r"\(\s*\*\s*" + m[2] + r"\s*\(", m[0]) else m[1]
        found.append((name, m[4], m[5] == "{", [struct_kind(x, rel) for x in plist],
                      ("void",) if re.sub(r"\b(?:extern|static|inline)\b", "", ret).strip() == "void" else struct_kind(ret, rel, True), m[2]))
    for name, label, is_def, kinds, ret, written in found:
        struct_sigs[label or labels.get(name, name)].append((is_def, rel, kinds, ret, written))
for key, entries in sorted(struct_sigs.items()):
    seen = set()
    for _, drel, dk, dret, _ in [e for e in entries if e[0]]:
        for is_def, rel, kinds, ret, name in entries:
            if is_def or rel in seen or (rel, name) in wrapped:
                continue
            # A larger struct's result: `S f(x)` and `void f(S *out, x)` are the same call.
            hid_d, hid_c = [bool(r and r[0] == "struct" and not 0 < r[1] <= 8) for r in (dret, ret)]
            for i, (a, b) in enumerate(zip(dk[hid_c and not hid_d:], kinds[hid_d and not hid_c:])):
                if not a or not b:
                    continue
                if (a[0] == "struct") != (b[0] == "struct") or a[0] == "struct" and a[1] and b[1] and a[1] > b[1]:
                    seen.add(rel)
                    report("struct-arg", rel, f"{key}:{i + 1}", f"{key} parameter {i + 1}: {a[-1]} in the definition ({drel}), {b[-1]} in {rel}: "
                           + ("the struct in the definition is larger" if a[0] == b[0] else "the N64 passes a struct in the registers, the Wii its address"))
                    break
            small = [x for x in (dret, ret) if x and x[0] == "struct" and 0 < x[1] <= 8]
            if small and dret and ret and dret[0] != ret[0] and rel not in seen:
                seen.add(rel)
                report("struct-arg", rel, key, f"{rel}: {name} returns {ret[-1]} here, {dret[-1]} in {drel}: a struct of {small[0][1]} bytes comes back in registers on the Wii")

# --- lost-result ---------------------------------------------------------------
# The same through a cast, ((s32 (*)(void))f)(): f is defined void.
voids = {}
for rel, text in texts.items():
    for m in re.finditer(r"^(?:static\s+|inline\s+|extern\s+)*void\s+(\w+)\s*\([^;{}]*\)\s*\{", text, re.M):
        voids.setdefault(m[1], set()).add(rel)
for rel, text in texts.items():
    for m in re.finditer(r"(.?)\s*\(\(\s*(?!void\s*\(\s*\*)((?:\w+[\s\*]+)+)\(\s*\*\s*\)\s*\((?:[^()]|\([^()]*\))*\)\s*\)\s*&?(\w+)\s*\)\s*\(", text):
        if m[3] in voids and m[1] not in (";", "}", "{", ":", ""):
            here = rel in voids[m[3]]
            report("lost-result", rel, m[3], f"{rel}: the result of {m[3]} is used through a cast, but {sorted(voids[m[3]])[0]} defines it void: "
                   + ("GCC may put it in line here, and the value is gone" if here else "what is left in the register, if nothing in it changes that (look at the Wii's code)"))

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

# Second names the Wii build already ties to the first: its aliases.h (`#define
# A B`, or ALIAS_OF(B), a weakref GCC knows of), `#pragma weak A = B` in the
# source, and the B_/D_/func_ names of one address that hh_fix.py joins.
one_name = {}
try:
    text = open(os.path.join(gdir, "aliases.h")).read()
    one_name.update(re.findall(r"(?m)^#define (\w+) (\w+)$", text))
    one_name.update(re.findall(r"\b(\w+)(?:\[\w*\])? ALIAS_OF\((\w+)\)", text))
except OSError:
    pass
joined = "hh_fix.py" in open(os.path.join(gdir, "Makefile")).read()
def tied(text):
    names = dict(one_name)
    names.update(re.findall(r"#\s*pragma\s+weak\s+(\w+)\s*=\s*(\w+)", text))
    if joined:
        types = collections.defaultdict(lambda: collections.defaultdict(set))
        for t, n, a, dims in re.findall(r"(?m)^\s*extern\s+([\w ]+?[\s*]+)([A-Za-z]+_(80[0-9A-F]{6}))\b\s*((?:\[[^\]]*\])*)\s*;", text):
            types[a][n].add(" ".join(t.split()) + dims)
        for a, by in types.items():
            if len(by) > 1 and len(set().union(*by.values())) == 1:
                names.update({n: min(by) for n in by if n != min(by)})
    return names
# How many bytes a variable of a plain type takes, from every declaration of it
# (the widest): one may lie in the middle of another (Elmo's D_8012F13B is the
# last byte of the u32 D_8012F138: the port read it before the u32 was written).
WIDTH = {"u8": 1, "s8": 1, "char": 1, "u16": 2, "s16": 2, "short": 2, "u32": 4, "s32": 4, "int": 4, "f32": 4,
         "float": 4, "long": 4, "u64": 8, "s64": 8, "f64": 8, "double": 8}
width = collections.defaultdict(int)
plain = r"(?m)^\s*(?:extern|volatile|static|\s)*\b(?:unsigned\s+|signed\s+)?(" + "|".join(WIDTH) + r")\s+(\**)\s*(\w+)\s*(?:=[^;]*)?;"
for f in sources + [os.path.join(d, n) for d, _, ns in os.walk(os.path.join(base, "include")) for n in ns if n.endswith(".h")]:
    try:
        text = open(f, errors="replace").read()
    except OSError:
        continue
    for t, stars, n in re.findall(plain, text):
        if n in data_addr or re.fullmatch(r"D_80[0-7][0-9A-F]{5}", n):
            width[n] = max(width[n], 4 if stars else WIDTH[t])
listed = r"(?m)^\s*extern\s+(?:unsigned\s+|signed\s+)?(" + "|".join(WIDTH) + r")\s+(\w+(?:\s*,\s*\w+)*)\s*;"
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
    same = tied(text)
    here = {n: WIDTH[t] for t, ns in re.findall(listed, text) for n in re.split(r"\s*,\s*", ns)} # as this file declares them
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
                    w = bool(re.match(WRITE if base is not None else r"[\s)]*" + WRITE, body[m.end():])) # (*(u32 *)&NAME) = too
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
        for a in sorted(by): # one that starts in the middle of another
            for b in range(a + 1, a + max([here.get(n, width[n]) for n, h, _, _ in by[a] if h == n] or [0])):
                if b in by:
                    by[a] = by[a] + by[b]
        for a, lst in by.items():
            names = {n for n, _, _, _ in lst}
            if len({same.get(n, n) for n in names}) < 2 or not any(w for _, _, w, _ in lst):
                continue
            key = (a, frozenset(names))
            if key in seen:
                continue
            seen.add(key)
            ways = sorted({h + (" (written)" if w else "") + ("" if g == fn else f" in {g}") for n, h, w, g in lst})
            report("two-names", os.path.relpath(f, decomp), f"{fn}:" + "/".join(sorted(names)),
                   f"{os.path.relpath(f, decomp)}: {fn}: 0x{a:08x} is {', '.join(ways)}")

# --- struct-pointer --------------------------------------------------------------
# Struct and union types by name; those with no members but a zero-length array
# are passed as nothing at all.
aggregates, empty = set(), set()
for text in texts.values():
    for m in re.finditer(r"\btypedef\s+(?:struct|union)\s+\w+\s+(\w+)\s*;", text):
        aggregates.add(m[1])
    for m in re.finditer(r"\b(typedef\s+)?(?:struct|union)\b\s*(\w*)\s*\{", text):
        depth, j = 1, m.end()
        while depth and j < len(text):
            depth += (text[j] == "{") - (text[j] == "}")
            j += 1
        names = {"struct " + m[2]} if m[2] else set()
        if m[1]:
            names |= {n.strip() for n in re.match(r"[^;]*", text[j:])[0].split(",") if re.fullmatch(r"\w+", n.strip())}
        aggregates |= names
        if re.fullmatch(r"\s*\w+\s+\w+\s*\[\s*0\s*\]\s*;\s*", text[m.end():j - 1]):
            empty |= names
def by_value(p):
    """The parameter's struct type if it is passed by value, else None."""
    p = re.sub(r"\b(?:const|volatile|register)\b", "", p)
    if "*" in p or "[" in p or "(" in p:
        return None
    words = p.split()
    typ = " ".join(words[:2]).replace("union ", "struct ") if words[:1] in (["struct"], ["union"]) else words[0] if words else ""
    return typ if typ in aggregates and typ not in empty else None
bv, static = {}, set()  # function -> (rel, {parameter: struct type}); those only their own file sees
for rel, text in texts.items():
    if rel.endswith(".c"):
        for m in sig.finditer(OLDSTYLE.sub(new_style, text)):
            if m[5] == "{" and m[2] not in ("if", "while", "for", "switch", "return", "sizeof"):
                plist = split_args(m[3])
                idx = {i: by_value(x) for i, x in enumerate(plist) if by_value(x)}
                if idx:
                    bv[m[2]] = (rel, idx)
                    if re.search(r"\bstatic\b", m[1]):
                        static.add(m[2])
if bv:
    ptrdecl = collections.defaultdict(list)  # pointer variable -> [(rel, parameters)]
    for rel, text in texts.items():
        for m in re.finditer(r"\(\s*\*\s*(\w+)\s*(?:\[[^\]]*\])?\s*\)\s*\(([^()]*(?:\([^()]*\)[^()]*)*)\)\s*[;=]", text):
            ptrdecl[m[1]].append((rel, [] if m[2].strip() in ("", "void") else split_args(m[2])))
    names = "|".join(map(re.escape, sorted(bv, key=len, reverse=True)))
    taken = re.compile(r"(?:(\w+)\s*=\s*)?(?:\(\s*[\w\s\*]+\)\s*)?&?\s*(?<![\w.>\"\\])(" + names + r")\b(?!\s*[\(\w\[=\"])")
    for rel, text in texts.items():
        code = re.sub(r'"(?:\\.|[^"\\\n])*"', '""', text)
        for m in taken.finditer(code):
            line_start = code.rfind("\n", 0, m.start(2)) + 1
            if code[line_start:m.start(2)].lstrip().startswith(("#", "extern", "typedef")):
                continue
            # A declaration or a variable that only shares the name.
            before = code[:m.start(2)].rstrip()
            if re.search(r"\b(?:[a-z]\d+|int|char|short|long|float|double|void|unsigned|[A-Z]\w*)\s*\**$", before) and not before.endswith("return"):
                continue
            frel, idx = bv[m[2]]
            if m[2] in static and rel != frel:
                continue
            decls = ptrdecl.get(m[1], []) if m[1] else []
            wrong = [(r, i, pl[i].strip()) for r, pl in decls for i, t in idx.items() if i < len(pl) and by_value(pl[i]) != t]
            if decls and not wrong:
                continue
            i, t = next(iter(idx.items()))
            how = (f"{m[1]} is declared in {wrong[0][0]} with {wrong[0][2]} there" if wrong else "look at what its callers pass")
            report("struct-pointer", frel, m[2],
                   f"{m[2]} ({frel}) takes parameter {i + 1} as a {t} by value; its address is taken in "
                   f"{rel}:{code.count(chr(10), 0, m.start(2)) + 1}: {how}")

# --- block-addr ------------------------------------------------------------------
block_var = re.compile(r"(?:^|(?<=[;{}]))\s*(static\s+)?((?:(?:const|volatile|struct|union|unsigned|signed|register)\s+)*[A-Za-z_]\w*(?:\s+|\s*\*+\s*))"
                       r"((?:\w+\s*(?:\[[^\]]*\]\s*)*(?:=\s*(?:\{[^;]*\}|[^;{},]*))?\s*,\s*\**\s*)*\w+\s*(?:\[[^\]]*\]\s*)*(?:=[^;]*)?);", re.S)
for f in sources:
    rel = os.path.relpath(f, decomp)
    text = re.sub(r"/\*.*?\*/|//[^\n]*", lambda m: "\n" * m[0].count("\n"), "".join(wii_lines(f)), flags=re.S)
    text = re.sub(r'"(?:\\.|[^"\\\n])*"', lambda m: '"' + " " * (len(m[0]) - 2) + '"', text)
    text = re.sub(r"(?m)^[ \t]*#[^\n]*", lambda m: " " * len(m[0]), text)
    opened = []
    for b in re.finditer(r"[{}]", text):
        if b[0] == "{":
            # (an initialiser's braces are no block)
            opened.append((b.end(), not text[:b.start()].rstrip().endswith(("=", ",", "{", "(")) or None))
            continue
        if not opened:
            continue
        start, block = opened.pop()
        outer = [o for o, is_block in opened if is_block]
        if not block or not outer:
            continue
        inside, after = text[start:b.start()], text[b.end():]
        # The block's own text, without the blocks in it (their variables are looked at there).
        own, depth = [], 0
        for i, c in enumerate(inside):
            depth -= c == "}"
            own.append(c if depth == 0 or c == "\n" else " ")
            depth += c == "{"
        names = {}
        for d in block_var.finditer("".join(own)):
            if d[1] or re.match(r"\s*(return|goto|case|else|extern|typedef)\b", d[2]):
                continue
            for n in re.finditer(r"(?:^|,)\s*\**\s*([A-Za-z_]\w*)\s*(\[)?", re.sub(r"\{[^{}]*\}|\([^()]*\)", "0", d[3])):
                names[n[1]] = bool(n[2])
        # What is left of the function after the block.
        depth, end = len(outer), len(after)
        for m in re.finditer(r"[{}]", after):
            depth += 1 if m[0] == "{" else -1
            if depth == 0:
                end = m.start()
                break
        for n, array in names.items():
            for m in re.finditer(r"(?<![\w.>])((?:\*\s*)?[A-Za-z_][\w.\[\]>-]*)\s*=\s*(?:\(\s*\w[\w\s]*\**\s*\)\s*)?(&\s*)?" + n + r"\b(\s*\[[^\]]*\])*\s*;", inside):
                # (&name[i] of a pointer is the place it points to, not its own)
                if not (array if m[3] and m[2] else m[2] or (array and not m[3])):
                    continue
                to = re.match(r"\*?\s*(\w+)", m[1])[1]
                before = inside[:m.start()]
                # Declared in the block itself: here, or before.
                if to in names or re.search(r"[\w*]\s*$", before) or \
                        re.search(r"[;{}]\s*(?:(?:struct|union|const)\s+)?[A-Za-z_]\w*[\s*]+(?:[^;(){}]*,\s*\**\s*)?" + to + r"\s*(?:\[[^\]]*\]\s*)*[;=,]", ";" + before):
                    continue
                if re.search(r"(?<![\w.>])" + re.escape(m[1]) + r"\s*=(?!=)", inside[m.end():]):
                    continue  # (set back before the block ends)
                local = m[1] == to and re.search(r"[\w*]\s*\**\s*\b" + to + r"\s*(?:=[^;]*)?[;,]", text[outer[0]:start])
                if local and not re.search(r"\b" + to + r"\b(?!\s*=(?!=))", after[:end]):
                    continue
                report("block-addr", rel, n, f"{rel}:{text.count(chr(10), 0, start + m.start()) + 1}: {' '.join(m[0].split())[:90]} ({n} is gone after the block)")

# --- options that keep GCC from reading more into the code than the N64 did ----
makefile = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), game, "Makefile")
options = " ".join(line for line in open(makefile) if not line.lstrip().startswith("#")).split()
for check, option in (("loop-option", "-fno-aggressive-loop-optimizations"), ("wrap-option", "-fwrapv")):
    if option not in options:
        report(check, "Makefile", "-", f"wii/{game}/Makefile does not pass {option}")

# --- result --------------------------------------------------------------------
new = [r for r in reports if (r[0], r[1], r[2]) not in reviewed]
for check in ("overlay-call", "dropped-arg", "arg-order", "arg-count", "param-type", "return-type", "struct-arg", "lost-result", "callback-type", "struct-pointer", "no-return", "stack-varargs", "local-addr", "block-addr", "short-array", "small-local", "placement", "endless-loop", "loop-option", "wrap-option", "two-names", "side-by-side"):
    items = [r for r in new if r[0] == check]
    if items:
        print(f"== {check}: {len(items)}")
        for _, file, sym, msg in items:
            print(f"  {msg}\n      [{check} {file} {sym}]")
print(f"{len(new)} to look at, {len(reports) - len(new)} already reviewed "
      f"({len(overlay)} overlay sections, {len(sources)} source files)")
sys.exit(1 if new else 0)
