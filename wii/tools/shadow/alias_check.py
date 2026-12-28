#!/usr/bin/env python3
"""One place in memory that a function reaches under two names, one of them writing.

A decomp names data as the original's code addressed it, so one place can have
two names: D_800631EA is the sixth halfword of gMotionHeader. GCC takes two
variables never to overlap and moves a read of one before a write of the other:
in Hybrid Heaven each motion got the length of the one before. static_checks.py
(two-names) reads the source, where an index of a structure or a field with a
name says nothing about its address; this reads the compiled code, where every
access has one.

    source toolchain/env.sh
    wii/tools/shadow/alias_check.py <game>

Reads the game's test build (wii/<game>/build; make SHOTS=1 first) and takes the
addresses from what the last run of shadow_check.py for the game left in
wii/out/shadow/<game>/ (--mips: that run's build for the N64 instead). Prints
for each function the addresses with their names, and in what order the compiled code reads (r) and
writes (w) the place, beside the original's order (? if it reaches it another
way, or the function was not in memory in the last dump). Places reached with
an index only known at run time are not seen. Harmless: the same order as the
original, separate branches, a write that never changes the value. Otherwise
give both one name under TARGET_WII:
#define D_800631EA (((u16 *)&gMotionHeader)[5]).
"""
import collections
import os
import re
import struct
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../..'))
SIZE = {0x20: 1, 0x24: 1, 0x21: 2, 0x25: 2, 0x23: 4, 0x27: 4, 0x31: 4, 0x35: 8, 0x37: 8, 0x22: 4, 0x26: 4,
        0x28: 1, 0x29: 2, 0x2B: 4, 0x39: 4, 0x3D: 8, 0x3F: 8, 0x2A: 4, 0x2E: 4}
WRITES = (0x28, 0x29, 0x2B, 0x39, 0x3D, 0x3F, 0x2A, 0x2E)


def elf(path):
    b = open(path, 'rb').read()
    shoff, = struct.unpack('>I', b[0x20:0x24])
    shent, shnum, shstr = struct.unpack('>HHH', b[0x2E:0x34])
    return b, [struct.unpack('>10I', b[shoff + i * shent:shoff + i * shent + 40]) for i in range(shnum)]


def text(b, off):
    return b[off:b.index(b'\0', off)].decode('latin-1')


def symbols(b, secs):
    for s in secs:
        if s[1] == 2:
            return [(text(b, secs[s[6]][4] + n), v, size, info, shn) for n, v, size, info, _, shn in
                    (struct.unpack('>IIIBBH', b[s[4] + 16 * i:s[4] + 16 * i + 16]) for i in range(s[5] // 16))]
    return []


def functions(path):
    """(name, code, {offset: (type, symbol)}) of an object's functions."""
    b, secs = elf(path)
    syms = symbols(b, secs)
    rels = collections.defaultdict(dict)
    for s in secs:
        if s[1] in (4, 9):  # with the offset in the entry (PowerPC), or in the code
            for i in range(s[4], s[4] + s[5], 12 if s[1] == 4 else 8):
                off, info = struct.unpack('>II', b[i:i + 8])
                sym = syms[info >> 8]
                rels[s[7]].setdefault(off, (info & 255, sym[0] if sym[3] & 15 != 3 else '')
                                      + (struct.unpack('>i', b[i + 8:i + 12]) if s[1] == 4 else ()))
    for name, v, size, info, shn in syms:
        if info & 15 == 2 and size and shn < len(secs):
            at = secs[shn][4] + v
            yield name, b[at:at + size], {o - v: r for o, r in rels[shn].items() if v <= o < v + size}


def accesses(code, rel):
    """(symbol, offset, size, write) of what the code reaches by name, in its order; None for a call."""
    regs, his = {}, {}
    for i in range(0, len(code) - 3, 4):
        w, = struct.unpack_from('>I', code, i)
        op, rs, rt, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 0xFFFF
        lo = imm - 0x10000 if imm & 0x8000 else imm
        kind, sym = rel.get(i, (0, ''))
        base = regs.get(rs)
        if kind == 5:  # HI16
            regs.pop(rt, None)
            his[rt] = (sym, imm << 16)
            continue
        if kind == 6:  # LO16
            base = (sym, his[rs][1]) if sym and rs in his and his[rs][0] == sym else None
        if op in SIZE:
            if base:
                yield base[0], base[1] + lo, SIZE[op], op in WRITES
            if op < 0x28 and op not in (0x31, 0x35):
                regs.pop(rt, None), his.pop(rt, None)
        elif op == 9:
            his.pop(rt, None) if rt != rs else None
            if base:
                regs[rt] = (base[0], base[1] + lo)
            else:
                regs.pop(rt, None)
        elif op == 0 and w & 63 in (0x21, 0x25, 0x2D) and rt == 0:  # move
            rd = w >> 11 & 31
            his.pop(rd, None)
            if base:
                regs[rd] = base
            else:
                regs.pop(rd, None)
        elif op == 0:
            if w & 63 == 9:
                yield None
            regs.pop(w >> 11 & 31, None), his.pop(w >> 11 & 31, None)
        elif op == 3:
            yield None
        elif op in (8, 10, 11, 12, 13, 14, 15, 24, 25):
            regs.pop(rt, None), his.pop(rt, None)


# PowerPC: opcode -> (bytes, writes, leaves the new address in the base register)
PPC = {32: (4, 0, 0), 33: (4, 0, 1), 34: (1, 0, 0), 35: (1, 0, 1), 36: (4, 1, 0), 37: (4, 1, 1), 38: (1, 1, 0), 39: (1, 1, 1),
       40: (2, 0, 0), 41: (2, 0, 1), 42: (2, 0, 0), 43: (2, 0, 1), 44: (2, 1, 0), 45: (2, 1, 1), 48: (4, 0, 0), 49: (4, 0, 1),
       50: (8, 0, 0), 51: (8, 0, 1), 52: (4, 1, 0), 53: (4, 1, 1), 54: (8, 1, 0), 55: (8, 1, 1)}


def accesses_ppc(code, rel):
    """accesses() of the Wii's code."""
    regs, his = {}, {}
    for i in range(0, len(code) - 3, 4):
        w, = struct.unpack_from('>I', code, i)
        op, rd, ra, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 0xFFFF
        lo = imm - 0x10000 if imm & 0x8000 else imm
        kind, sym, add = rel.get(i) or rel.get(i + 2) or (0, '', 0)
        base = regs.get(ra) if ra else None
        if kind in (4, 6) and op == 15:  # lis with @ha (or @h)
            regs.pop(rd, None)
            his[rd] = (sym, add)
            continue
        if kind == 4:  # @l: the relocation holds the whole offset
            base, lo = ((sym, 0), add) if sym else (None, 0)
        if op in PPC:
            size, write, update = PPC[op]
            if base:
                yield base[0], base[1] + lo, size, bool(write)
            if update:
                if base:
                    regs[ra] = (base[0], base[1] + lo)
                else:
                    regs.pop(ra, None)
            if not write and op < 48:
                regs.pop(rd, None)
        elif op == 14:  # addi
            if base:
                regs[rd] = (base[0], base[1] + lo)
            else:
                regs.pop(rd, None)
        elif op == 31 and w >> 1 & 0x3FF == 444 and w >> 11 & 31 == rd:  # mr
            if rd in regs:
                regs[ra] = regs[rd]
            else:
                regs.pop(ra, None)
        elif op == 18 and w & 1 or op == 19 and w >> 1 & 0x3FF == 528 and w & 1:  # bl, bctrl
            yield None
            for r in [0] + list(range(3, 13)):
                regs.pop(r, None)
        elif op == 31:
            x = w >> 1 & 0x3FF
            regs.pop(ra if x in (28, 60, 124, 284, 316, 412, 444, 476, 24, 536, 792, 824, 26, 922, 954) else rd, None)
        elif op in (20, 21, 23, 24, 25, 26, 27, 28, 29):
            regs.pop(ra, None)
        elif op in (7, 8, 12, 13, 15):
            regs.pop(rd, None)


def original(game, out):
    """{function: its code in the original}, of those run.txt knows (the last dump's)."""
    ram, loads, fns, files = None, [], [], {}
    for l in open(f'{out}/run.txt'):
        f = l.split()
        if l.startswith('ram '):
            ram = open(f[1], 'rb').read()
        elif l.startswith('load ') and f[1][:2] != '9f':
            if f[2] not in files:
                files[f[2]] = open(f[2], 'rb').read()
            loads.append((int(f[1], 16), int(f[4], 16), files[f[2]], int(f[3], 16)))
        elif l.startswith('fn '):
            fns.append((int(f[1], 16), f[4]))
    fns.sort()
    res = {}
    for (at, name), (after, _) in zip(fns, fns[1:] + [(fns[-1][0] + 0x1000, '')] if fns else []):
        n = min(after - at, 0x8000)
        for start, size, data, off in loads:
            if start <= at < start + size:
                res[name] = data[off + at - start:off + at - start + n]
                break
        else:
            if ram and at >> 24 == 0x80:
                res[name] = ram[at & 0x7FFFFF:(at & 0x7FFFFF) + n]
    return res


def order(code):
    """{byte: 'rwr...'}: how the original's code reaches places by address, in its order."""
    regs, res = {}, collections.defaultdict(str)
    for i in range(0, len(code) - 3, 4):
        w, = struct.unpack_from('>I', code, i)
        op, rs, rt, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 0xFFFF
        lo = imm - 0x10000 if imm & 0x8000 else imm
        if op == 15:
            regs[rt] = imm << 16
        elif op in SIZE:
            if rs in regs:
                for k in range(SIZE[op]):
                    res[(regs[rs] + lo + k) & 0xFFFFFFFF] += 'w' if op in WRITES else 'r'
            if op < 0x28 and op not in (0x31, 0x35):
                regs.pop(rt, None)
        elif op in (9, 13) and rs in regs:
            regs[rt] = (regs[rs] + lo if op == 9 else regs[rs] | imm) & 0xFFFFFFFF
        elif op == 0 and w & 63 in (0x21, 0x25, 0x2D) and rt == 0 and rs in regs:
            regs[w >> 11 & 31] = regs[rs]
        elif op == 0:
            regs.pop(w >> 11 & 31, None)
        elif op in (8, 9, 10, 11, 12, 13, 14, 24, 25):
            regs.pop(rt, None)
    return res


def main():
    args = [a for a in sys.argv[1:] if a != '--mips']
    if len(args) != 1 or args[0].startswith('-'):
        print(__doc__)
        return 2
    game, wii = args[0], len(args) == len(sys.argv) - 1
    out = f'{ROOT}/wii/out/shadow/{game}'
    build = f'{ROOT}/wii/{game}/build' if wii else f'{out}/build'
    where = {n: v for n, v, _, _, shn in symbols(*elf(f'{out}/c.elf')) if shn == 0xFFF1}
    found = total = 0
    code_of = original(game, out)
    for d, _, files in sorted(os.walk(build)):
        for f in sorted(files):
            if not f.endswith('.o') or re.match(r'/(rt|rel|link)', d[len(build):]) or open(f'{d}/{f}', 'rb').read(20)[18:] != (b'\0\x14' if wii else b'\0\x08'):
                continue
            for name, code, rel in functions(f'{d}/{f}'):
                total += 1
                by = collections.defaultdict(list)  # byte -> (symbol, offset, write, calls before)
                calls = 0
                for a in (accesses_ppc if wii else accesses)(code, rel):
                    if a is None:
                        calls += 1
                    elif a[0] in where:
                        for k in range(a[2]):
                            by[where[a[0]] + a[1] + k].append((a[0], a[1], a[3], calls))
                lines = {}
                for at in sorted(by):
                    if len({s for s, _, _, _ in by[at]}) > 1 and any(w for _, _, w, _ in by[at]):
                        # only where nothing but the compiler keeps the two apart: no call between a write and the other name
                        near = any(x[0] != y[0] and (x[2] or y[2]) and x[3] == y[3] for x in by[at] for y in by[at])
                        what = tuple(dict.fromkeys(f"{s}{'+0x%x' % o if o > 0 else '-0x%x' % -o if o < 0 else ''} {'w' if w else 'r'}" for s, o, w, _ in by[at]))
                        if near and what not in lines:
                            lines[what] = at
                if lines:
                    found += 1
                    was = order(code_of.get(name, b''))
                    for what, at in lines.items():
                        now = ''.join('w' if w else 'r' for _, _, w, _ in by[at])
                        lines[what] = at, f"[{now}, original {was.get(at, '?')}]"
                    print(f"{name} ({os.path.relpath(d, build)}/{f[:-2]}.c): "
                          + '; '.join(f"{at:08x} {', '.join(w)} {how}" for w, (at, how) in list(lines.items())[:6]) + (f' and {len(lines) - 6} more' if len(lines) > 6 else ''))
    print(f'{game}: {total} functions, {found} reach one place under two names')


if __name__ == '__main__':
    sys.exit(main())
