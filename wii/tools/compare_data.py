#!/usr/bin/env python3
"""Compare the initial data the N64 build and the Wii build have at the same
N64 addresses (the ranges a game's Makefile keeps fixed, N64_FIXED_RANGES).

Usage: compare_data.py <n64 elf> <wii elf> <lo-hi>[,<lo-hi>...]

Both builds place every variable of those ranges at its N64 address, so their
initial bytes should be the same, except for pointers to code (the N64's
0x70000000-0x7fffffff or 0x80000000-0x80400000 code against the Wii's
program). Anything else is data the Wii build compiled differently (a macro
expanded another way, a struct laid out differently). Prints the differing
words grouped by the N64 symbol they belong to.
"""
import bisect
import struct
import sys


def load(path):
    data = open(path, "rb").read()
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    secs = []
    for i in range(shnum):
        f = struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize)
        secs.append(f)
    return data, secs


def read(img, secs, addr, size):
    """Initial bytes at a RAM address, or None where no section has bytes."""
    for (name, typ, flags, saddr, off, ssize, link, info, align, ent) in secs:
        if typ == 1 and (flags & 2) and saddr <= addr and addr + size <= saddr + ssize:  # PROGBITS, ALLOC
            return img[off + addr - saddr:off + addr - saddr + size]
        if typ == 8 and (flags & 2) and saddr <= addr and addr + size <= saddr + ssize:  # NOBITS
            return bytes(size)
    return None


def symbols(img, secs):
    symtab = next(s for s in secs if s[1] == 2)
    strtab = secs[symtab[6]]
    out = []
    for k in range(symtab[5] // symtab[9]):
        st_name, value, size, info, other, shndx = struct.unpack_from(">IIIBBH", img, symtab[4] + k * symtab[9])
        if info & 0xF != 1 or size == 0:  # objects with a size
            continue
        end = img.index(b"\0", strtab[4] + st_name)
        out.append((value, size, img[strtab[4] + st_name:end].decode()))
    out.sort()
    return out


n64_img, n64_secs = load(sys.argv[1])
wii_img, wii_secs = load(sys.argv[2])
ranges = [tuple(int(x, 16) for x in r.split("-")) for r in sys.argv[3].split(",")]
syms = symbols(n64_img, n64_secs)
starts = [s[0] for s in syms]


def owner(addr):
    i = bisect.bisect_right(starts, addr) - 1
    if i >= 0 and syms[i][0] <= addr < syms[i][0] + syms[i][1]:
        return syms[i][2]
    return "?"


def is_code_pointer(a, b):
    n64_code = 0x70000000 <= a < 0x80000000 or 0x80000400 <= a < 0x80020000
    wii_code = 0x80400000 <= b < 0x81800000
    return n64_code and wii_code


diffs = {}
for lo, hi in ranges:
    for addr in range(lo, hi, 4):
        a = read(n64_img, n64_secs, addr, 4)
        b = read(wii_img, wii_secs, addr, 4)
        if a is None or b is None or a == b:
            continue
        va, vb = struct.unpack(">I", a)[0], struct.unpack(">I", b)[0]
        if is_code_pointer(va, vb):
            continue
        # A pointer to the same contents elsewhere (string literals and
        # constants: the N64 keeps them in its data segment, the Wii build
        # in its own read-only data).
        if 0x80000000 <= va < 0x80400000 and 0x80000000 <= vb < 0x81800000:
            ta, tb = read(n64_img, n64_secs, va, 16), read(wii_img, wii_secs, vb, 16)
            if ta is not None and tb is not None:
                # Strings: compare up to the terminator.
                if b"\0" in ta and ta.split(b"\0")[0] == tb.split(b"\0")[0] and len(ta.split(b"\0")[0]) > 0:
                    continue
                if ta == tb:
                    continue
        diffs.setdefault(owner(addr), []).append((addr, va, vb))

for name, words in sorted(diffs.items(), key=lambda kv: -len(kv[1])):
    first = words[0]
    print(f"{name}: {len(words)} words differ, first at {first[0]:08x}: n64 {first[1]:08x} wii {first[2]:08x}")
if not diffs:
    print("no differences")
