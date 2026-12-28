#!/usr/bin/env python3
"""The files' own (static) variables in the .mdebug section of an ELF built
with IDO, which the symbol table leaves out: {file: {name: address}}. Where the
link dropped that section, of_objects() takes them from the object files and
the link's map."""
import collections
import os
import re
import struct
import sys


KIND = {2: '.data', 3: '.bss', 13: '.sdata', 14: '.sbss', 15: '.rodata'}


def statics(elf, base=None):
    """base: for an object file, where the link put its sections."""
    out = collections.defaultdict(dict)
    shoff, = struct.unpack('>I', elf[32:36])
    entsize, num = struct.unpack('>HH', elf[46:50])
    sec = [struct.unpack('>10I', elf[shoff + i * entsize:shoff + i * entsize + 40]) for i in range(num)]
    for s in sec:
        if s[1] != 0x70000005 or not s[5]:
            continue
        h = struct.unpack('>HH23I', elf[s[4]:s[4] + 96])
        if h[0] != 0x7009:
            continue
        # counts and places, after magic, version: line (3), then pairs
        nsym, symoff, ssoff, nfd, fdoff = h[9], h[10], h[16], h[19], h[20]
        for f in range(nfd):
            fd = struct.unpack('>7I', elf[fdoff + f * 72:fdoff + f * 72 + 28])
            adr, rss, issbase, cbss, isymbase, csym = fd[:6]
            def text(i):
                at = ssoff + issbase + i
                return elf[at:elf.index(b'\0', at)].decode('latin1')
            name = text(rss) if rss != 0xFFFFFFFF else ''
            for i in range(isymbase, isymbase + csym):
                iss, value, bits = struct.unpack('>3I', elf[symoff + i * 12:symoff + i * 12 + 12])
                st, sc = bits >> 26, bits >> 21 & 31
                # stStatic in scData, scBss, scSData, scSBss, scRData
                if st == 2 and sc in KIND and base is not None:
                    if KIND[sc] in base: out[name].setdefault(text(iss), base[KIND[sc]] + value)
                elif st == 2 and sc in KIND and value:
                    out[name].setdefault(text(iss), value)
    return out


def of_objects(map_file, root):
    """root: the folder the map's paths start from."""
    base, out = collections.defaultdict(dict), {}
    for line in re.sub(r'(?m)^( \.\S+)\n +0x', r'\1 0x', open(map_file, errors='replace').read()).split('\n'):
        m = re.match(r' (\.\w+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+\.o)$', line)
        if m and int(m[3], 16):
            base[m[4]].setdefault('.rodata' if m[1] == '.rdata' else m[1], int(m[2], 16) & 0xFFFFFFFF)
    for o, secs in base.items():
        path = os.path.join(root, o)
        if os.path.exists(path):
            for file, own in statics(open(path, 'rb').read(), secs).items():
                out.setdefault(file, {}).update(own)
    return out


if __name__ == '__main__':
    for f, v in statics(open(sys.argv[1], 'rb').read()).items():
        for n, a in v.items():
            print(f'{a:08x} {n} {f}')
