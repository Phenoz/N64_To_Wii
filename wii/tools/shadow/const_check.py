#!/usr/bin/env python3
"""Numbers with a fraction that the port's C has and the original's code does not.

A decomp proves its C by the machine code it compiles to. The constants beside
the code are sometimes not part of that proof, and then a wrong one stays:
BattleTanx 2's flame was divided by 64 where the original divides by 4. This
lists, for each function of the port, the constants the original loads that
its C (compiled for the N64's processor by shadow_check.py) does not have.

    source toolchain/env.sh
    wii/tools/shadow/const_check.py <game>

Left out: constants written down in the function's source, or the product or
quotient of two numbers side by side (compilers load one constant in many ways).

Uses what the last run of shadow_check.py for the game left in
wii/out/shadow/<game>/ (any run without --only: run.txt, c.elf). One line for
each function: the constants only the C has, and those only the original has.
A constant may come from a header or be worked out beforehand (2 * PI / 360),
and a variable without a name looks like one, so read the original's code
before changing anything.
"""
import math
import os
import re
import struct
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../..'))


other = {}  # a constant made with lui, read as a float: the same bits as a double, and the other way round


def constants(code, load, pool):
    """{value: '@address' or ''} of the floats and doubles the instructions of `code` load: from memory (at an address pool() accepts) or made with lui."""
    hi, found = {}, {}
    # addresses loaded into an odd register whose next word goes into the one below it
    odd, even = {}, {}
    for i in range(0, len(code) - 3, 4):
        w, = struct.unpack_from('>I', code, i)
        if w >> 26 == 15:
            hi[w >> 16 & 31] = (w & 0xFFFF) << 16
        elif w >> 26 == 0x31 and w >> 21 & 31 in hi:
            a = (hi[w >> 21 & 31] + (w & 0xFFFF) - ((w & 0x8000) << 1)) & 0xFFFFFFFF
            (odd if w >> 16 & 1 else even)[a] = w >> 16 & 31
    halves = {a for a, r in odd.items() if even.get(a + 4) == r - 1}
    hi = {}
    for i in range(0, len(code) - 3, 4):
        w, = struct.unpack_from('>I', code, i)
        op, rs, rt, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 0xFFFF
        lo = imm - 0x10000 if imm & 0x8000 else imm
        if op == 15:  # lui
            hi[rt] = imm << 16
        elif op in (9, 13) and rs in hi:  # addiu, ori
            hi[rt] = (hi[rs] + lo if op == 9 else hi[rs] | imm) & 0xFFFFFFFF
        elif op in (0x31, 0x35) and rs in hi:  # lwc1, ldc1
            a = (hi[rs] + lo) & 0xFFFFFFFF
            n = 4 if op == 0x31 else 8
            b = load(a, n) if pool(a) else None
            if not b or len(b) != n:
                continue
            v, = struct.unpack('>f' if n == 4 else '>d', b)
            if n == 4 and rt & 1 and a in halves:
                # a double in two halves, the upper one into the odd register, or two floats
                d, = struct.unpack('>d', load(a, 8))
                other[d] = v
                v = d
            elif n == 4 and not rt & 1 and a - 4 in halves:
                other[v] = struct.unpack('>d', load(a - 4, 8))[0]
            found.setdefault(v, f'@{a:x}')
        elif op == 0x11 and rs in (4, 5) and rt in hi:  # mtc1, dmtc1
            one, = struct.unpack('>f', struct.pack('>I', hi[rt]))
            two, = struct.unpack('>d', struct.pack('>II', hi[rt], 0))  # the upper half of a double
            half = rs == 5 or w >> 11 & 1
            found.setdefault(two if half else one, '')
            if rs == 4:
                other[two if half else one] = one if half else two
        elif op in (0x23, 0x25, 0x21, 0x20, 0x24) or op in (8, 10, 11, 12, 13, 14):
            hi.pop(rt, None)
        elif op == 0:
            hi.pop(w >> 11 & 31, None)
    return found


def same(a, b):
    if a == b:
        return True
    if math.isnan(a) or math.isnan(b) or math.isinf(a) or math.isinf(b) or not a or not b:
        return False
    # a float beside the double it was rounded from; two doubles have to be the same
    # (0.9 and 0.9f as a double are not)
    try:
        x, y = (struct.unpack('>f', struct.pack('>f', v))[0] for v in (a, b))
    except OverflowError:
        return False
    return x == y and (x == a or y == b)


def touched(code, reads):
    """The addresses the code writes to by name, with `reads` also those it reads or takes."""
    hi, found = {}, set()
    for i in range(0, len(code) - 3, 4):
        w, = struct.unpack_from('>I', code, i)
        op, rs, rt, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 0xFFFF
        lo = imm - 0x10000 if imm & 0x8000 else imm
        if op == 15:
            hi[rt] = imm << 16
        elif op in (9, 13) and rs in hi:
            hi[rt] = (hi[rs] + lo if op == 9 else hi[rs] | imm) & 0xFFFFFFFF
            if reads:
                found.add(hi[rt])
        elif op >= 0x20:
            if rs in hi and (reads or op in (0x28, 0x29, 0x2B, 0x39, 0x3D, 0x3F)):
                found.add((hi[rs] + lo) & 0xFFFFFFFF)
            if op < 0x28 or op == 0x37:
                hi.pop(rt, None)
        elif op in (8, 9, 10, 11, 12, 13, 14):
            hi.pop(rt, None)
        elif op == 0:
            hi.pop(w >> 11 & 31, None)
    return found


def end(code):
    """Where a function ends: after the first return that no branch jumps over."""
    far = 0
    for i in range(0, len(code) - 3, 4):
        w, = struct.unpack_from('>I', code, i)
        op = w >> 26
        if op in (1, 4, 5, 6, 7, 20, 21, 22, 23) or op == 0x11 and w >> 21 & 31 == 8:
            far = max(far, i + 4 + 4 * ((w & 0xFFFF) - ((w & 0x8000) << 1)))
        elif w == 0x03E00008 and i >= far - 4:
            return i + 8
    return len(code)


def known(v, others):
    if v in (0, 1, -1, 2, 0.5, 2 ** 31, 2 ** 32) or not 1e-7 < abs(v) < 1e10:
        return True  # everywhere, or an address or code read as a number
    return any(same(v, o) or same(-v, o) or (o and same(v, 1 / o)) for o in others)


NUMBER = re.compile(r'(?<![\w.])(?:0[xX][0-9a-fA-F]+|(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)')


def written(text, name):
    """The numbers in the source outside other functions, and what two side by side give multiplied or divided."""
    text = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"', lambda m: '"' + name + '"' if m[0] == '"' + name + '"' else ' ', text, flags=re.S)
    label = re.search(r'(\w+)\s*\([^;{}]*\)\s*__asm__\s*\(\s*"' + name + '"', text)
    names = r'\b(?:' + name + ('|' + label[1] if label else '') + r')\s*\('
    body = re.compile(r'^\w[^;{}]*\)\s*\{.*?^\}', re.M | re.S)
    own = next((m[0] for m in body.finditer(text) if re.search(names, m[0].split('{')[0])), None)
    if own:
        # with the functions it calls: a compiler may have put them in it
        text = body.sub(lambda m: m[0] if m[0] == own or any(re.search(r'\b' + n + r'\b', own) for n in re.findall(r'(\w+)\s*\(', m[0].split('{')[0])[-1:]) else '', text)
    plain, pairs = set(), set()
    value = lambda n: float(int(n, 16) if n[:2] in ('0x', '0X') else float(n))
    text = re.sub(r'\b(?:func|D|sub|jtbl)_?[0-9A-Fa-f]+\w*', ' ', text)
    plain = {value(n) for n in NUMBER.findall(text)}
    for m in re.finditer('(?=(' + NUMBER.pattern + r')[fFuUlL)\s]*([*/])[(\s]*(' + NUMBER.pattern + '))', text):
        a, b = value(m[1]), value(m[3])
        if b:
            pairs.add(a * b if m[2] == '*' else a / b)
    return plain, pairs


def main():
    if len(sys.argv) != 2 or sys.argv[1].startswith('-'):
        print(__doc__)
        return 2
    game = sys.argv[1]
    out = f'{ROOT}/wii/out/shadow/{game}'
    lines = open(f'{out}/run.txt').read().split('\n')
    ram = next((l.split()[1] for l in lines if l.startswith('ram ')), None)
    if ram is None:
        sys.exit('no dump named in run.txt')
    ram = open(ram, 'rb').read()
    b = open(f'{out}/c.elf', 'rb').read()
    shoff, = struct.unpack('>I', b[0x20:0x24])
    shent, shnum = struct.unpack('>HH', b[0x2E:0x32])
    secs = [struct.unpack('>10I', b[shoff + i * shent:shoff + i * shent + 40]) for i in range(shnum)]
    def mine(a, n):
        for s in secs:
            if s[1] == 1 and s[3] <= a and a + n <= s[3] + s[5]:
                return b[s[4] + a - s[3]:s[4] + a - s[3] + n]

    loads, files = [], {}
    for l in lines:
        f = l.split()
        if l.startswith('load ') and f[1][:2] != '9f':
            if f[2] not in files:
                files[f[2]] = open(f[2], 'rb').read()
            loads.append((int(f[1], 16), int(f[4], 16), files[f[2]], int(f[3], 16)))

    def theirs(a, n):
        for start, size, data, off in loads:
            if start <= a and a + n <= start + size:
                return data[off + a - start:off + a - start + n]
        return ram[a - 0x80000000:a - 0x80000000 + n] if 0x80000000 <= a < 0x80800000 else None

    fns, src = [], ''
    for l in lines:
        f = l.split()
        if l.startswith('obj '):
            src = f[1]
        elif l.startswith('fn '):
            fns.append((int(f[1], 16), int(f[2], 16), f[4], src))
    def until_next(places):
        places = sorted(set(places))
        return dict(zip(places, places[1:] + [places[-1] + 0x1000]))
    ends, cends = until_next(f[0] for f in fns), until_next(f[1] for f in fns)
    # variables, not constants: what the original writes to, and what the C reads by name
    vary = set()
    for at, c, name, _ in fns:
        code = theirs(at, min(ends[at] - at, 0x8000))
        if code:
            vary |= touched(code[:end(code)], False)
        vary |= {a for a in touched(mine(c, cends[c] - c) or b'', True) if a >> 24 != 0x9F}
    named = {int(m[1], 16) for m in re.finditer(r'= 0x([0-9a-f]+);', open(f'{out}/link.ld').read())}
    texts = {}
    n = bad = 0
    for at, c, name, src in fns:
        code = theirs(at, min(ends[at] - at, 0x8000))
        if not code:
            continue
        old = constants(code, theirs, lambda a: True)
        code = code[:end(code)]
        new = constants(mine(c, cends[c] - c) or b'', mine, lambda a: a >> 24 == 0x9F)
        n += 1
        only = sorted(v for v in new if not known(v, old))
        their = constants(code, theirs, lambda a: a not in named and a not in vary)
        gone = sorted(v for v in their if not known(v, new) and not (v in other and known(other[v], new)))
        if only or gone:
            path = os.path.join(ROOT, game + '-decomp', re.sub(r'^game/', '', src))
            if path not in texts:
                texts[path] = open(path, errors='replace').read() if os.path.isfile(path) else ''
            plain, pairs = written(texts[path], name)
            only = [v for v in only if v in plain or -v in plain] or only
            gone = [v for v in gone if not any(same(abs(x), o) for x in (v, other.get(v, v)) for o in plain)]
            gone = [v for v in gone if not any(same(abs(v), o) for o in pairs)]
        if gone:
            bad += 1
            print(f"{name} ({src}): C {' '.join('%.7g' % v for v in only) or '-'} | original "
                  f"{' '.join('%.7g%s' % (v, their[v]) for v in gone[:12]) or '-'}")
    print(f'{game}: {n} functions, {bad} whose constants differ')


if __name__ == '__main__':
    sys.exit(main())
