#!/usr/bin/env python3
"""Runs single functions of an N64 game's code outside a console: enough of
the VR4300 (32 and 64-bit integer, single and double precision, rounding
modes of cvt.w, branches with their delay slots) for one function with given arguments on given memory.

For checking the C a port uses in place of handwritten assembly: compile the
C for the same processor (compile_c), run both on the same memory (a dump of
the original's RAM, or random numbers) and compare what they return and
write. wii/pd/tests/check_asm_c.py does this for Perfect Dark.

    m = Machine(); m.load_elf('game.elf'); m.load_ram(open('ram.bin','rb').read())
    v0, f0 = m.call(addr, a0, a1, f12=1.0)
"""
import ctypes
import math
import os
import re
import struct
import subprocess

M32, M64 = 0xFFFFFFFF, 0xFFFFFFFFFFFFFFFF
STOP = 0xDEAD0000


def f32(x):
    return ctypes.c_float(x).value


def f2w(x):
    if x != x:
        return 0x7FBFFFFF      # the processor's own NaN
    return struct.unpack('>I', struct.pack('>f', x) if abs(x) <= 3.4028234e38 or x != x or math.isinf(x)
                         else struct.pack('>f', math.copysign(math.inf, x)))[0]


def w2f(w):
    return struct.unpack('>f', struct.pack('>I', w))[0]


def s32(x):
    x &= M32
    return x - 0x100000000 if x & 0x80000000 else x


def s64(x):
    x &= M64
    return x - (1 << 64) if x >> 63 else x


def s16(x):
    return x - 0x10000 if x & 0x8000 else x


def round_even(x):
    r = math.floor(x)
    d = x - r
    return r + 1 if d > 0.5 or (d == 0.5 and r & 1) else r


class Fault(Exception):
    pass


class Machine:
    def __init__(self):
        self.regions = []      # (start, end, bytearray), the last one added first
        self.pages = {}        # address >> 16: the regions that reach into it
        self.symbols = {}
        self.cache = {}
        self.hooks = {}        # address: python function(machine)
        self.trace = None      # set to a list to collect the addresses run
        self.old = {}          # words written since the last mark(): address -> what was there

    def add(self, start, data):
        for r in self.regions:
            if r[0] <= start and start + len(data) <= r[1]:
                r[2][start - r[0]:start - r[0] + len(data)] = data
                return
        r = (start, start + len(data), bytearray(data))
        self.regions.insert(0, r)
        for k in range(start >> 16, (start + len(data) - 1 >> 16) + 1):
            self.pages.setdefault(k, []).insert(0, r)

    def load_ram(self, data, start=0x80000000):
        self.add(start, data)

    def load_elf(self, path, only=None):
        b = open(path, 'rb').read()
        assert b[:4] == b'\x7fELF' and b[5] == 2, 'not a big-endian ELF'
        shoff, = struct.unpack('>I', b[0x20:0x24])
        shent, shnum = struct.unpack('>HH', b[0x2E:0x32])
        secs = [struct.unpack('>10I', b[shoff + i * shent:shoff + i * shent + 40]) for i in range(shnum)]
        for (name, typ, flags, addr, off, size, link, info, align, ent) in secs:
            if flags & 2 and size and (only is None or only(addr)):
                self.add(addr, b[off:off + size] if typ != 8 else bytes(size))
            if typ == 2:
                stro = secs[link][4]
                for i in range(size // 16):
                    n, v, sz, inf, oth, shn = struct.unpack('>IIIBBH', b[off + i * 16:off + i * 16 + 16])
                    if n and shn:
                        e = b.index(b'\0', stro + n)
                        self.symbols[b[stro + n:e].decode('latin-1')] = v
        self.cache = {}

    def region(self, a, n=4):
        for r in self.pages.get(a >> 16, ()):
            if r[0] <= a and a + n <= r[1]:
                return r
        raise Fault(f'access to {a:08x}')

    def rd(self, a, n):
        r = self.region(a, n)
        return int.from_bytes(r[2][a - r[0]:a - r[0] + n], 'big')

    def wr(self, a, n, v):
        r = self.region(a, n)
        w = a & ~3
        if w not in self.old:
            self.old[w] = bytes(r[2][w - r[0]:w - r[0] + 4])
            if (a + n - 1) & ~3 != w:
                self.old.setdefault(w + 4, bytes(r[2][w + 4 - r[0]:w + 8 - r[0]]))
        r[2][a - r[0]:a - r[0] + n] = (v & ((1 << 8 * n) - 1)).to_bytes(n, 'big')

    def mark(self):
        """Forget what was written so far: undo() comes back to here."""
        self.old = {}

    def undo(self):
        for a, d in self.old.items():
            r = self.region(a)
            r[2][a - r[0]:a - r[0] + 4] = d
        self.old = {}

    # doubles: an even/odd pair of single registers (compiled code)
    def dget(self, r):
        return struct.unpack('>d', struct.pack('>II', self.f[r + 1], self.f[r]))[0]

    def dset(self, r, x):
        self.f[r + 1], self.f[r] = struct.unpack('>II', struct.pack('>d', x))

    def call(self, addr, *args, f12=None, f14=None, regs=None, fregs=None, sp=0x807FF000, limit=5000000):
        """regs/fregs: registers set beforehand, for assembly with its own calling rules."""
        R = self.r = [0] * 32
        F = self.f = [0] * 32
        self.hi = self.lo = self.cc = self.fcr = 0
        R[29] = s32(sp)
        R[31] = s32(STOP)
        for i, a in enumerate(args):
            if i < 4:
                R[4 + i] = s32(a)
            else:
                self.wr(sp + 4 * i, 4, a)
        if f12 is not None:
            F[12] = f2w(f12)
        if f14 is not None:
            F[14] = f2w(f14)
        for k, v in (regs or {}).items():
            R[k] = s32(v)
        for k, v in (fregs or {}).items():
            F[k] = v if isinstance(v, int) else f2w(v)
        pc, npc, n = addr, addr + 4, 0
        while pc != STOP:
            n += 1
            if n > limit:
                raise Fault('does not end')
            h = self.hooks.get(pc)
            if h:
                h(self)
                pc = R[31] & M32
                npc = pc + 4
                continue
            if self.trace is not None:
                self.trace.append(pc)
            w = self.cache.get(pc)
            if w is None:
                w = self.cache[pc] = self.rd(pc, 4)
            t = npc + 4
            try:
                t = self.step(w, npc, t)
            except Fault as e:
                raise Fault(f'{e} at {pc:08x}') from None
            if t == -1:        # a likely branch not taken: skips its delay slot
                pc, npc = npc + 4, npc + 8
            else:
                pc, npc = npc, t
        self.count = n
        return R[2] & M32, w2f(F[0])

    def step(self, w, npc, t):
        """One instruction; npc: the delay slot's address; returns what follows it.
        Registers are signed Python integers, sign-extended as the processor has them."""
        R, F = self.r, self.f
        op = w >> 26
        rs, rt, rd = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
        imm = w & 0xFFFF
        sim = s16(imm)
        if op == 0:
            fn = w & 63
            sa = (w >> 6) & 31
            a, b = R[rs], R[rt]
            if fn == 0: v = s32(b << sa)
            elif fn == 2: v = s32((b & M32) >> sa)
            elif fn == 3: v = s32(b >> sa)
            elif fn == 4: v = s32(b << (a & 31))
            elif fn == 6: v = s32((b & M32) >> (a & 31))
            elif fn == 7: v = s32(b >> (a & 31))
            elif fn == 8: return a & M32
            elif fn == 9:
                if rd: R[rd] = s32(npc + 4)
                return a & M32
            elif fn in (13, 52):
                if fn == 13 or a == b: raise Fault('trap')
                return t
            elif fn == 15: return t
            elif fn == 16: v = self.hi
            elif fn == 17: self.hi = a; return t
            elif fn == 18: v = self.lo
            elif fn == 19: self.lo = a; return t
            elif fn == 20: v = s64(b << (a & 63))
            elif fn == 22: v = s64((b & M64) >> (a & 63))
            elif fn == 23: v = b >> (a & 63)
            elif fn in (24, 25):
                p = s32(a) * s32(b) if fn == 24 else (a & M32) * (b & M32)
                self.lo, self.hi = s32(p), s32(p >> 32)
                return t
            elif fn in (28, 29):
                p = a * b if fn == 28 else (a & M64) * (b & M64)
                self.lo, self.hi = s64(p), s64(p >> 64)
                return t
            elif fn in (26, 27, 30, 31):
                x, y = ((s32(a), s32(b)) if fn == 26 else (a & M32, b & M32) if fn == 27 else
                        (a, b) if fn == 30 else (a & M64, b & M64))
                if y:
                    q = abs(x) // abs(y)
                    q = -q if (x < 0) != (y < 0) else q
                    ext = s32 if fn < 28 else s64
                    self.lo, self.hi = ext(q), ext(x - q * y)
                return t
            elif fn in (32, 33): v = s32(a + b)
            elif fn in (34, 35): v = s32(a - b)
            elif fn == 36: v = a & b
            elif fn == 37: v = a | b
            elif fn == 38: v = a ^ b
            elif fn == 39: v = ~(a | b)
            elif fn == 42: v = int(a < b)
            elif fn == 43: v = int((a & M64) < (b & M64))
            elif fn in (44, 45): v = s64(a + b)
            elif fn in (46, 47): v = s64(a - b)
            elif fn in (56, 60): v = s64(b << (sa + (fn - 56) * 8))
            elif fn in (58, 62): v = s64((b & M64) >> (sa + (fn - 58) * 8))
            elif fn in (59, 63): v = b >> (sa + (fn - 59) * 8)
            else: raise Fault(f'instruction {w:08x}')
            if rd: R[rd] = v
            return t
        if op == 17: return self.fpu(w, npc, t)
        if op in (2, 3):
            if op == 3: R[31] = s32(npc + 4)
            return (npc & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
        if op in (4, 5, 6, 7, 20, 21, 22, 23) or op == 1:
            if op == 1:
                c = (R[rs] >= 0) if rt & 1 else (R[rs] < 0)
                likely = rt & 2
                if rt & 16: R[31] = s32(npc + 4)
            else:
                k = op & 3
                c = (R[rs] == R[rt], R[rs] != R[rt], R[rs] <= 0, R[rs] > 0)[k]
                likely = op & 16
            if c: return npc + (sim << 2)
            return -1 if likely else t
        if op in (8, 9): v = s32(R[rs] + sim)
        elif op in (24, 25): v = s64(R[rs] + sim)
        elif op == 10: v = int(R[rs] < sim)
        elif op == 11: v = int((R[rs] & M64) < (sim & M64))
        elif op == 12: v = R[rs] & imm
        elif op == 13: v = R[rs] | imm
        elif op == 14: v = R[rs] ^ imm
        elif op == 15: v = s32(imm << 16)
        else:
            a = (R[rs] + sim) & M32
            if op == 32: v = self.rd(a, 1); v = v - 256 if v & 128 else v
            elif op == 33: v = s16(self.rd(a, 2))
            elif op == 34: n = 4 - (a & 3); v = s32(self.rd(a, n) << (8 * (4 - n)) | R[rt] & ((1 << 8 * (4 - n)) - 1))
            elif op == 35: v = s32(self.rd(a, 4))
            elif op == 36: v = self.rd(a, 1)
            elif op == 37: v = self.rd(a, 2)
            elif op == 38: n = (a & 3) + 1; v = s32(self.rd(a & ~3, n) | R[rt] & ~((1 << 8 * n) - 1) & M32)
            elif op == 39: v = self.rd(a, 4)
            elif op == 55: v = s64(self.rd(a, 4) << 32 | self.rd(a + 4, 4))
            elif op == 40: self.wr(a, 1, R[rt]); return t
            elif op == 41: self.wr(a, 2, R[rt]); return t
            elif op == 42: n = 4 - (a & 3); self.wr(a, n, (R[rt] & M32) >> (8 * (4 - n))); return t
            elif op == 43: self.wr(a, 4, R[rt]); return t
            elif op == 63: self.wr(a, 4, R[rt] >> 32); self.wr(a + 4, 4, R[rt]); return t
            elif op == 46: n = (a & 3) + 1; self.wr(a & ~3, n, R[rt]); return t
            elif op == 47: return t
            elif op == 49: F[rt] = self.rd(a, 4); return t
            elif op == 53: F[rt + 1], F[rt] = self.rd(a, 4), self.rd(a + 4, 4); return t
            elif op == 57: self.wr(a, 4, F[rt]); return t
            elif op == 61: self.wr(a, 4, F[rt + 1]); self.wr(a + 4, 4, F[rt]); return t
            else: raise Fault(f'instruction {w:08x}')
        if rt: R[rt] = v
        return t

    def fpu(self, w, npc, t):
        R, F = self.r, self.f
        fmt, ft, fs, fd, fn = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31, w & 63
        if fmt == 0:
            if ft: R[ft] = s32(F[fs])
            return t
        if fmt == 4: F[fs] = R[ft] & M32; return t
        if fmt == 2:
            if ft: R[ft] = s32(self.fcr & ~(1 << 23) | self.cc << 23) if fs == 31 else 0
            return t
        if fmt == 6:
            if fs == 31: self.fcr, self.cc = R[ft] & M32, R[ft] >> 23 & 1
            return t
        if fmt == 8:
            if bool(self.cc) == bool(ft & 1): return npc + (s16(w & 0xFFFF) << 2)
            return -1 if ft & 2 else t
        if fmt == 20:
            v = float(s32(F[fs]))
            if fn == 32: F[fd] = f2w(f32(v))
            elif fn == 33: self.dset(fd, v)
            else: raise Fault(f'instruction {w:08x}')
            return t
        dbl = fmt == 17
        if not dbl and fmt != 16: raise Fault(f'instruction {w:08x}')
        get = self.dget if dbl else lambda r: w2f(F[r])
        if fn == 6:
            F[fd] = F[fs]
            if dbl: F[fd + 1] = F[fs + 1]
            return t
        if fn in (5, 7) and not dbl:
            F[fd] = F[fs] & 0x7FFFFFFF if fn == 5 else F[fs] ^ 0x80000000
            return t
        a = get(fs)
        if self.fcr & 3 and fn < 5: raise Fault('arithmetic with another rounding mode')
        if fn < 4:
            b = get(ft)
            if fn == 0: v = a + b
            elif fn == 1: v = a - b
            elif fn == 2: v = a * b
            elif b: v = a / b
            else: v = math.nan if a == 0 or a != a else math.copysign(math.inf, a) * math.copysign(1, b)
        elif fn == 4: v = math.sqrt(a) if a >= 0 else math.nan
        elif fn == 5: v = abs(a)
        elif fn == 7: v = -a
        elif fn in (12, 13, 14, 15, 36):
            k = 12 + (self.fcr & 3) if fn == 36 else fn     # cvt.w: as the control register says
            if a != a or math.isinf(a): F[fd] = 0x7FFFFFFF; return t
            i = round_even(a) if k == 12 else int(a) if k == 13 else math.ceil(a) if k == 14 else math.floor(a)
            F[fd] = i & M32 if -2**31 <= i < 2**31 else 0x7FFFFFFF
            return t
        elif fn == 32: F[fd] = f2w(f32(a)); return t
        elif fn == 33: self.dset(fd, a); return t
        elif fn >= 48:
            b = get(ft)
            un = a != a or b != b
            self.cc = int((fn & 1 and un) or (fn & 2 and not un and a == b) or (fn & 4 and not un and a < b))
            return t
        else: raise Fault(f'instruction {w:08x}')
        if dbl: self.dset(fd, v)
        else: F[fd] = f2w(f32(v))
        return t


def differences(o, p, stack):
    """Words of RAM (0x8.......) two machines left different since mark(), their
    stacks aside: (address, the first's, the second's)."""
    out = []
    for a in sorted(set(o.old) | set(p.old)):
        if a >> 28 == 8 and not stack[0] <= a < stack[1]:
            x, y = o.rd(a, 4), p.rd(a, 4)
            if x != y:
                out.append((f'{a:08x}', f'{x:08x}', f'{y:08x}'))
    return out


# What GCC may call by itself, in C.
HELPERS = """
typedef unsigned long long u64; typedef long long s64;
void *memset(void *d, int c, unsigned n) { volatile char *p = d; while (n--) *p++ = c; return d; }
void *memcpy(void *d, const void *s, unsigned n) { volatile char *p = d; const char *q = s; while (n--) *p++ = *q++; return d; }
static u64 divide(u64 a, u64 b, u64 *rest) {
    u64 q = 0, r = 0; int i;
    for (i = 63; i >= 0; i--) { r = r << 1 | (a >> i & 1); if (r >= b) { r -= b; q |= 1ULL << i; } }
    *rest = r; return q;
}
u64 __udivdi3(u64 a, u64 b) { u64 r; return divide(a, b, &r); }
u64 __umoddi3(u64 a, u64 b) { u64 r; divide(a, b, &r); return r; }
s64 __divdi3(s64 a, s64 b) { u64 r, q = divide(a < 0 ? -a : a, b < 0 ? -b : b, &r); return (a < 0) != (b < 0) ? -q : q; }
s64 __moddi3(s64 a, s64 b) { u64 r; divide(a < 0 ? -a : a, b < 0 ? -b : b, &r); return a < 0 ? -r : r; }
long lrint(double x) { union { double d; int w[2]; } u; u.d = x + 6755399441055744.0; return u.w[1]; }
long lrintf(float x) { return lrint(x); }
"""


# As N64_OWN_MATH in wii/runtime.mk: the game's own functions, not GCC's.
OWN_MATH = [f'-fno-builtin-{n}{f}' for n in 'sin cos tan asin acos atan atan2 sincos exp log pow'.split() for f in ('', 'f')]


def compile_c(sources, out, base, symbols_from, cflags, prefix='mips-linux-gnu-'):
    """The C files, compiled for the N64's processor and linked at base; names
    they do not define are taken from the original's ELF. Source toolchain/env.sh first."""
    os.makedirs(out, exist_ok=True)
    objs = []
    helper = os.path.join(out, 'helper.c')
    with open(helper, 'w') as f:
        f.write(HELPERS)
    for s in [*sources, helper]:
        o = os.path.join(out, os.path.basename(s) + '.o')
        subprocess.run([prefix + 'gcc-12', '-EB', '-mabi=32', '-march=mips2', '-mfp32', '-mno-abicalls', '-fno-pic', '-G0', '-mlong-calls',
                        '-O2', '-ffp-contract=off', '-fno-strict-aliasing', '-fwrapv', '-fno-stack-protector', '-w',
                        *OWN_MATH, *cflags,
                        '-c', s, '-o', o], check=True)
        objs.append(o)
    # The C's own variables that the original has too: at the original's addresses.
    def names(files, kinds):
        r = subprocess.run([prefix + 'nm', *files], capture_output=True, text=True, check=True).stdout.split('\n')
        return {p[2]: p[0] for p in (x.split() for x in r) if len(p) == 3 and p[1] in kinds}
    orig = names([symbols_from], 'DBSGRCATW')
    mine = names(objs, 'DBSGRC')
    script = os.path.join(out, 'original.ld')
    with open(script, 'w') as f:
        for n, a in orig.items():
            if re.fullmatch(r'[A-Za-z_]\w*', n):
                f.write(f'{n} = 0x{a};\n' if n in mine else f'PROVIDE({n} = 0x{a});\n')
    elf = os.path.join(out, 'c.elf')
    subprocess.run([prefix + 'ld', '-EB', '-m', 'elf32btsmip', '-Ttext', hex(base), '-e', '0', '--allow-multiple-definition',
                    '--unresolved-symbols=report-all', *objs, script, '-o', elf], check=True)
    return elf
