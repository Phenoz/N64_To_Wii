#!/usr/bin/env python3
"""Addresses for the Hybrid Heaven link.

As wii/hwtr/gen_syms.py (names and addresses from the decomp's ELF, the
game's data at its N64 addresses), with the overlays: 91 code overlays in
13 RAM slots, loaded by the game itself (fileLoad). The decomp names many
things per file (`osRecvMesg____amMain_0c2be6d2`), tied to an address by
its linker scripts; the ELF has them all.

A name the Wii objects leave undefined, at N64 address A:
- a function start in the main program or in an overlay that has its slot
  to itself: the Wii function of a name at A, or the runtime's;
- a function start in a slot several overlays share: A itself. Each load
  of an overlay writes branches at its function addresses to its Wii
  functions (hh_stubs.c, hh_overlay_loaded), so a call to A reaches the
  overlay loaded there, as on the N64;
- anything else (data, ROM offsets): A.

Inputs:
  <readelf -s>  `readelf -s -W` of the decomp's ELF
  <readelf -S>  `readelf -S -W` of the decomp's ELF
  <undefined>   symbols the Wii objects leave undefined (nm -u)
  <defined>     symbols the Wii objects define (nm -g --defined-only)
  <ovl defs>    `<segment> <name> <nm type>`: what each overlay object
                defines (hh_ovl_objs.py; per-overlay copies renamed
                `<name>__hh_<segment>`)
Outputs:
  <syms.ld>     PROVIDE() lines
  <tramp.c>     the branch tables: the main program's (written at start),
                each overlay's (written at each load of its file), and
                main's functions below 0x80003400 (no room for a branch
                there: pointers to them in loaded data are rewritten)
"""
import collections
import re
import sys

syms_path, sects_path, undef_path, def_path, ovl_defs_path, out_ld, out_tramp = sys.argv[1:8]

LOW = 0x80003400          # below: the Wii's exception vectors and globals
MAIN = (0x80000400, None)  # end: .main_bss's end (below)

undefined = {l.strip() for l in open(undef_path) if l.strip()}
defined = {l.strip() for l in open(def_path) if l.strip()}

# Sections: index -> (name, addr, size); segments: name -> [lo, hi).
sect = {}
for line in open(sects_path):
    m = re.match(r"\s*\[\s*(\d+)\]\s+(\S+)\s+(\S+)\s+([0-9a-f]{8})\s+[0-9a-f]+\s+([0-9a-f]+)", line)
    if m:
        sect[int(m[1])] = (m[2], int(m[4], 16), int(m[5], 16))
segs = {}
for idx, (name, addr, size) in sect.items():
    m = re.match(r"\.(entry|main|file\d+)(_bss)?$", name)
    if not m or addr < 0x80000000:
        continue
    seg = "main" if m[1] in ("entry", "main") else m[1]
    lo, hi = segs.get(seg, (addr, addr + size))
    segs[seg] = (min(lo, addr), max(hi, addr + size))
seg_of_sect = {}
for idx, (name, addr, size) in sect.items():
    m = re.match(r"\.(entry|main|file\d+)(_bss)?$", name)
    if m:
        seg_of_sect[idx] = "main" if m[1] in ("entry", "main") else m[1]

# Code overlays: segments with functions (below). Data files (.fileNNN
# without code) are not overlays here.
funcs_at = collections.defaultdict(list)   # address -> [(segment, name, global)]
addr_of = {}
for line in open(syms_path):
    p = line.split()
    if len(p) < 8 or not p[0].endswith(":"):
        continue
    try:
        a = int(p[1], 16)
    except ValueError:
        continue
    typ, bind, ndx, name = p[3], p[4], p[6], p[7]
    if ndx == "UND" or "." in name:
        continue
    if typ == "FUNC" and ndx.isdigit() and int(ndx) in seg_of_sect:
        funcs_at[a].append((seg_of_sect[int(ndx)], name, bind == "GLOBAL"))
    if bind == "GLOBAL" or typ != "FUNC":
        addr_of.setdefault(name, a)

# `-z muldefs` keeps one symbol per name, so an overlay's function whose
# name another overlay in its slot also defines is not in the N64 symbol
# table: it got no branch, and the Wii link dropped it as unused. Such a
# function's name is its address (13 of them: func_802408F0 in files 13 to
# 22; file 25's func_801BF1A0, the demo's set-up, which the game ran as MIPS
# code when the title went to the demo).
by_name = 0
for line in open(ovl_defs_path):
    p = line.split()
    if len(p) != 3 or p[2] not in "Tt":
        continue
    seg, orig = p[0], p[1].split("__hh_")[0]
    m = re.fullmatch(r"func_([0-9A-F]{8})", orig)
    if not m or seg not in segs:
        continue
    a = int(m[1], 16)
    if segs[seg][0] <= a < segs[seg][1] and not any(s == seg for s, _, _ in funcs_at.get(a, [])):
        funcs_at[a].append((seg, orig, True))
        by_name += 1

code_segs = {s for lst in funcs_at.values() for s, _, _ in lst}
# Slots: overlays whose ranges overlap share one.
def overlaps(a, b):
    return segs[a][0] < segs[b][1] and segs[b][0] < segs[a][1]
shared = {s for s in code_segs if s != "main" and any(t != s and overlaps(s, t) for t in code_segs if t != "main")}

def segs_mapping(a):
    return [s for s in code_segs if segs[s][0] <= a < segs[s][1]]

# libultra functions the game calls by address whose source is not built
# here (tools/hh/libultra.json placeholders): their Wii versions.
WII_NAMES = {"sqrtf": "hh_sqrtf", "fsin": "sinf", "bzero": "hh_bzero", "bcopy": "hh_bcopy",
             "__ull_div": "hh_ull_div", "__ll_mul": "hh_ll_mul", "__ull_to_d": "hh_ull_to_d",
             "__d_to_ull": "hh_d_to_ull", "__osDisableInt": "hh_osDisableInt",
             "__osRestoreInt": "hh_osRestoreInt"}


def wii_func(a, seg=None):
    for s, n, g in funcs_at.get(a, []):
        if seg is not None and s != seg:
            continue
        if n in defined:
            return n
        if seg is not None and f"{n}__hh_{seg}" in defined:
            return f"{n}__hh_{seg}"
        # The Wii stand-ins for libultra's functions get the main program's
        # branch too: D_8002FC20 (sqrtf) is called by its address
        # (camera_set_position), and reached MIPS code without it.
        if seg in (None, "main") and WII_NAMES.get(n) in defined:
            return WII_NAMES[n]
    return None

LOW_NAMES = {0x80000300: ["osTvType"], 0x80000308: ["osRomBase"], 0x8000030C: ["osResetType"],
             0x80000318: ["osMemSize"]}
LIBC = {"__divdi3", "__moddi3", "__udivdi3", "__umoddi3", "__fixdfdi", "__floatdidf", "__fixsfdi",
        "__floatdisf", "__fixunsdfdi", "__fixunssfdi", "__ll_div", "__ll_mul", "__ll_rem", "__ull_div",
        "__ull_rem", "__ll_lshift", "__ll_rshift", "__ull_rshift", "__d_to_ll", "__f_to_ll", "__ll_to_d",
        "__ll_to_f", "__d_to_ull", "__f_to_ull", "__ull_to_d", "__ull_to_f"}

missing, unresolved, dynamic = [], [], 0
with open(out_ld, "w") as f:
    f.write("/* Generated by gen_syms.py - do not edit. */\n")
    for name in sorted(undefined - defined):
        a = addr_of.get(name)
        if a is None:
            continue  # the Wii's libraries, or the linker says what is missing
        if 0x80000000 <= a < 0x80000400:
            w = [n for n in LOW_NAMES.get(a, []) if n in defined]
            if w:
                f.write(f"PROVIDE({name} = {w[0]});\n")
            else:
                # The address itself (D_80000000 in a camera table is the
                # number 0x80000000); listed, as code reading it reads the
                # Wii's boot globals.
                f.write(f"PROVIDE({name} = 0x{a:08X});\n")
                unresolved.append(name)
            continue
        if a in funcs_at:
            owners = {s for s, _, _ in funcs_at[a]}
            # A data name at a function's address is the address itself
            # (D_80107830: where the boot loads overlay file008), not the
            # Wii's copy of the function; a call through it still works,
            # by the branch written at the N64 address.
            if owners & shared or name.startswith("D_"):
                f.write(f"PROVIDE({name} = 0x{a:08X});\n")
                dynamic += 1
                continue
            w = wii_func(a)
            if w:
                f.write(f"PROVIDE({name} = {w});\n")
            elif name not in LIBC:
                missing.append(f"{name}@{a:08X}")
            continue
        f.write(f"PROVIDE({name} = 0x{a:08X});\n")

# What an overlay in a shared slot defines and changes (its data and BSS):
# at its N64 address, where the game's load of the overlay puts its first
# values and clears its BSS each time, as on the N64. A linker script
# assignment outranks the object's definition, whose bytes are left unused.
placed_ovl, unplaced_ovl = 0, []
with open(out_ld, "a") as f:
    for line in open(ovl_defs_path):
        p = line.split()
        if len(p) != 3 or p[0] not in shared or p[2] not in "DdBbGgSsRr":
            continue
        seg, name, orig = p[0], p[1], p[1].split("__hh_")[0]
        a = addr_of.get(orig)
        # Read-only data stays in the Wii program, except a name another
        # overlay has a function at: the game calls that name (file 25's
        # D_8038BD3C() is file 100's demoCamReady; file 57 has a string of
        # that name), and the call has to reach the address's branch.
        # Also a name other objects use: another overlay in the slot has
        # its own variable there (file 99's string D_8038CD70 is, in file 57,
        # the count of punches, followed by the list the battle menu reads
        # at +4; left in the Wii program, the menu read Wii memory and showed
        # no move names). Loaded, each overlay finds its own bytes there.
        if p[2] in "Rr" and not (a is not None and any(s != seg for s, _, _ in funcs_at.get(a, []))) \
                and orig not in undefined:
            continue
        if a is None or not (segs[seg][0] <= a < segs[seg][1]):
            unplaced_ovl.append(f"{name}")
            continue
        f.write(f"{name} = 0x{a:08X};\n")
        placed_ovl += 1

# Branch tables.
main_t, low_t, ovl_t = [], [], collections.defaultdict(list)
for a in sorted(funcs_at):
    for s in sorted({s for s, _, _ in funcs_at[a]}):
        w = wii_func(a, s)
        if not w:
            continue
        if s == "main":
            (low_t if a < LOW else main_t).append((a, w))
        else:
            ovl_t[int(s[4:])].append((a, w))
with open(out_tramp, "w") as f:
    f.write("/* Generated by gen_syms.py - do not edit. N64 function address -> Wii function. */\n")
    f.write("typedef struct { unsigned int n64; void *wii; } Tramp;\n")
    names = sorted({w for _, w in main_t + low_t} | {w for t in ovl_t.values() for _, w in t})
    ref = {}
    for i, w in enumerate(names):
        ref[w] = f"hh_f{i}"
        f.write(f'extern char hh_f{i}[] __asm__("{w}");\n')
    def table(var, rows):
        f.write(f"const Tramp {var}[] = {{\n")
        for a, w in rows:
            f.write(f"    {{ 0x{a:08x}, {ref[w]} }},\n")
        f.write("    { 0, 0 }\n};\n")
    table("n64rt_trampolines", main_t)
    table("n64_low_funcs", low_t)
    for n, rows in sorted(ovl_t.items()):
        table(f"hh_ovl_{n:03d}", rows)
    f.write("const Tramp *const hh_ovl_tramps[625] = {\n")
    for n in sorted(ovl_t):
        f.write(f"    [{n}] = hh_ovl_{n:03d},\n")
    f.write("};\n")
    # Each overlay's slot: [lo, hi), for the loads.
    f.write("const unsigned int hh_ovl_range[625][2] = {\n")
    for s in sorted(code_segs - {"main"}):
        f.write(f"    [{int(s[4:])}] = {{ 0x{segs[s][0]:08x}, 0x{segs[s][1]:08x} }},\n")
    f.write("};\n")

sys.stderr.write(f"gen_syms: {by_name} overlay functions found by their names\n")
sys.stderr.write(f"gen_syms: {len(main_t)} main trampolines, {len(low_t)} low functions, "
                 f"{sum(len(t) for t in ovl_t.values())} overlay ones in {len(ovl_t)} overlays "
                 f"({len(shared)} share a slot); {dynamic} names call a shared slot by address\n")
sys.stderr.write(f"gen_syms: {placed_ovl} variables of shared-slot overlays at their N64 addresses"
                 + (f"; {len(unplaced_ovl)} with no N64 address keep a Wii one: {' '.join(unplaced_ovl[:30])}"
                    if unplaced_ovl else "") + "\n")
if missing:
    sys.stderr.write(f"gen_syms: {len(missing)} functions called are not built: {' '.join(missing[:60])}\n")
if unresolved:
    sys.stderr.write(f"gen_syms: {len(unresolved)} names below 0x80000400 with no Wii variable (their address): {' '.join(unresolved)}\n")
