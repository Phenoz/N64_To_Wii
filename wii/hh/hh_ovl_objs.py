#!/usr/bin/env python3
"""The game objects as the Hybrid Heaven link takes them.

The decomp links with `-z muldefs`: overlays that share a RAM slot may
define the same name (`func_802408F0` in files 12 to 22, the cutscene
overlays' data), each its own code or data at that address. Here every
overlay's copy gets a name of its own, `<name>__hh_fileNNN` (objcopy
--redefine-sym, which renames the overlay's own uses too). Other objects
keep the plain name, which gen_syms.py points at the address: the branch
there goes to the overlay loaded at the time, as on the N64.

Function-local and file-local variables (`static`) of an overlay in a
shared slot stay in the Wii program, with no N64 address to go to. On the
N64 each load of the overlay sets them to their first values again; here
they get global names (`hh_st_<segment>_<n>`) and a table, by file number,
of each one's address, size and first value (<statics out>), which the
overlay hook uses to do the same (hh_stubs.c).

Usage: hh_ovl_objs.py <sections> <out dir> <list out> <defs out> <statics out> <object>...
  <sections>     `readelf -S -W` of the decomp's ELF (which overlays share a slot)
  <list out>     the objects to link, one per line (changed copies in <out dir>)
  <defs out>     `<segment> <name> <nm type>` for each global an overlay object
                 defines, under its final name
  <statics out>  C source: the statics' table
"""
import collections
import os
import re
import subprocess
import sys

sects_path, out_dir, list_out, defs_out, statics_out = sys.argv[1:6]
objects = sys.argv[6:]


def seg_of(obj):
    m = re.search(r"/src/(file\d+)/", obj)
    return m[1] if m else None


# Overlays sharing a slot: their RAM ranges overlap another code overlay's.
segs = {}
for line in open(sects_path):
    m = re.match(r"\s*\[\s*\d+\]\s+\.(file\d+)(_bss)?\s+\S+\s+([0-9a-f]{8})\s+[0-9a-f]+\s+([0-9a-f]+)", line)
    if m:
        lo, hi = int(m[3], 16), int(m[3], 16) + int(m[4], 16)
        a, b = segs.get(m[1], (lo, hi))
        segs[m[1]] = (min(a, lo), max(b, hi))
code = {seg_of(o) for o in objects if seg_of(o) in segs}
shared = {s for s in code if any(t != s and segs[s][0] < segs[t][1] and segs[t][0] < segs[s][1] for t in code)}


def tool(*args):
    return subprocess.run(list(args), check=True, capture_output=True, text=True).stdout


defs = collections.defaultdict(list)  # object -> [(name, type)]
segs_defining = collections.defaultdict(set)
statics = collections.defaultdict(list)  # object -> [(name, section, size)]
for obj in objects:
    seg = seg_of(obj)
    if not seg:
        continue
    for line in tool("powerpc-eabi-nm", "-g", "--defined-only", obj).splitlines():
        p = line.split()
        if len(p) == 3:
            defs[obj].append((p[2], p[1]))
            segs_defining[p[2]].add(seg)
    if seg in shared:
        for line in tool("powerpc-eabi-objdump", "-t", obj).splitlines():
            p = line.split()
            # `addr l O .bss.phase.1 size phase.1`
            if len(p) == 6 and p[1] == "l" and p[2] == "O" and re.match(r"\.s?(data|bss)\b", p[3]):
                statics[obj].append((p[5], p[3], int(p[4], 16)))

shared_names = {n for n, s in segs_defining.items() if len(s) > 1}
final, rows, renamed = [], [], 0
table = collections.defaultdict(list)  # file number -> [(global name, size, first bytes or None)]
k = 0
for obj in objects:
    seg = seg_of(obj)
    mine = [n for n, _ in defs.get(obj, []) if n in shared_names]
    st = statics.get(obj, [])
    if not mine and not st:
        final.append(obj)
    else:
        dst = os.path.join(out_dir, seg, os.path.basename(obj))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        args = ["powerpc-eabi-objcopy"]
        for n in mine:
            args.append(f"--redefine-sym={n}={n}__hh_{seg}")
        for n, sec, size in st:
            g = f"hh_st_{seg}_{k}"
            k += 1
            args += [f"--globalize-symbol={n}"]
            init = None
            if not re.match(r"\.s?bss", sec):
                tmp = dst + ".sec"
                subprocess.run(["powerpc-eabi-objcopy", "-O", "binary", f"--only-section={sec}", obj, tmp], check=True)
                init = open(tmp, "rb").read()[:size]
                os.remove(tmp)
            table[int(seg[4:])].append((g, size, init, n))
        subprocess.run(args + [obj, dst], check=True)
        # renamed after globalizing (objcopy applies --redefine-sym first)
        if st:
            ren = [f"--redefine-sym={n}={g}" for (n, _, _), (g, _, _, _) in
                   zip(st, table[int(seg[4:])][-len(st):])]
            subprocess.run(["powerpc-eabi-objcopy"] + ren + [dst], check=True)
        final.append(dst)
        renamed += len(mine)
    for n, t in defs.get(obj, []):
        rows.append(f"{seg} {n + '__hh_' + seg if n in shared_names else n} {t}")

open(list_out, "w").write("\n".join(final) + "\n")
open(defs_out, "w").write("\n".join(sorted(rows)) + "\n")
with open(statics_out, "w") as f:
    f.write("/* Generated by hh_ovl_objs.py - do not edit. The statics of overlays in\n"
            "   shared slots: set to their first values at each load (hh_stubs.c). */\n")
    f.write("typedef struct { void *at; unsigned int size; const unsigned char *init; } HHStatic;\n")
    for fn, items in sorted(table.items()):
        for g, size, init, n in items:
            f.write(f"extern char {g}[]; /* {n} */\n")
            if init is not None:
                f.write(f"static const unsigned char {g}_init[{len(init)}] = {{{', '.join(str(b) for b in init)}}};\n")
        f.write(f"static const HHStatic st_{fn:03d}[] = {{\n")
        for g, size, init, n in items:
            f.write(f"    {{ {g}, {size}, {g + '_init' if init is not None else '0'} }},\n")
        f.write("    { 0, 0, 0 }\n};\n")
    f.write("const HHStatic *const hh_ovl_statics[625] = {\n")
    for fn in sorted(table):
        f.write(f"    [{fn}] = st_{fn:03d},\n")
    f.write("};\n")
print(f"hh_ovl_objs: {len(shared_names)} names defined by more than one overlay, {renamed} definitions renamed; "
      f"{k} statics reset at each load")
