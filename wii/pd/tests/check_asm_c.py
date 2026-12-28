#!/usr/bin/env python3
"""Is the C the port uses for Perfect Dark's handwritten assembly the same?

The decomp has C versions (src/lib/modelasm_c.c, mtx_c.c, lib_2f490_c.c) of
the assembly that poses models, multiplies matrices and tests lines against
triangles, and wii/pd/pd_asm.c has more (portals, bulk matrices). This runs
both, the original's code from the matching build and
the C compiled for the same processor (wii/tools/mipsrun.py), and compares
every result bit for bit: the helpers on random numbers, the function that
poses a model on each character in dumps of the original's memory.

    source toolchain/env.sh
    wii/pd/tests/check_asm_c.py [ram-05900.bin ...]

A dump: a test script with the line "dump <frame>" run by
wii/reference/run-reference.sh with N64RT_DUMP_DIR=<folder>. Not in the
repository: it is the game's memory.
"""
import os
import random
import struct
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
sys.path.insert(0, os.path.join(ROOT, 'wii/tools'))
from mipsrun import Machine, Fault, compile_c, differences, f2w, f32, w2f  # noqa: E402

D = os.path.join(ROOT, 'pd-decomp')
ELF = os.path.join(D, 'build/ntsc-final/stage1.elf')
CFLAGS = [f'-I{D}/{i}' for i in ('include', 'include/PR', 'src/include', 'src/generated/ntsc-final', 'src/lib/ultra/audio')] + (
    '-DTARGET_WII -D_LANGUAGE_C -D_FINALROM -DNDEBUG -DTARGET_N64 -DVERSION=2 -DMATCHING=0 -DPAL=0 -DPIRACYCHECKS=0 '
    '-DROM_SIZE=32 -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DAVOID_UB=1 -std=gnu99 -funsigned-char '
    '-ftrivial-auto-var-init=zero').split()
BUF = 0x80600000       # scratch for the random tests
STACK = (0x807E0000, 0x80800000)


def machines(c_elf, ram):
    code = lambda a: a >> 28 == 7                 # the game's code is mapped at 0x70000000 and 0x7f000000
    o, p = Machine(), Machine()
    for m in (o, p):
        m.load_ram(ram)
        m.load_elf(ELF, only=code if any(ram) else None)
    p.load_elf(c_elf)
    return o, p


def rnd(r):
    k = r.random()
    if k < 0.1:
        return float(r.choice([0, 1, -1, 0.5]))
    return f32(r.uniform(-1, 1) * 10 ** r.choice([-3, 0, 0, 0, 2, 4]))


def helpers(c_elf, n=100):
    r = random.Random(1)
    o, p = machines(c_elf, bytes(0x800000))
    M, V, W = BUF, BUF + 0x100, BUF + 0x200      # two inputs and an output
    tests = {
        'sinf': 'f', 'cosf': 'f',
        'mtx4_load_identity': (W,), 'mtx4_mult_mtx4_in_place': (M, V), 'mtx4_mult_mtx4': (M, V, W),
        'mtx4_rotate_vec_in_place': (M, V), 'mtx4_rotate_vec': (M, V, W),
        'mtx4_transform_vec_in_place': (M, V), 'mtx4_transform_vec': (M, V, W),
        'mtx00015be0': (M, V), 'mtx00015be4': (M, V, W), 'mtx3_copy': (M, W), 'mtx4_copy': (M, W),
        'mtx3_to_mtx4': (M, W), 'mtx4_to_mtx3': (M, W), 'mtx4_set_translation': (V, M), 'mtx_f2l': (M, W),
        'mtx_f2l_bulk': (M, 2), 'mtx00015df0': 'm', 'mtx00015e24': 'm', 'mtx00015e4c': 'm', 'mtx00015e80': 'm', 'mtx00015ea8': 'm',
        'mtx00015edc': 'm', 'mtx00015f04': 'm', 'mtx00015f4c': 'm', 'mtx00015f88': 'm',
        # the output over the first input, as some callers have it
        'mtx4_mult_mtx4 over its first': (M, V, M), 'mtx00015be4 over its first': (M, V, M),
        'mtx4_rotate_vec over its input': (M, V, V), 'mtx4_transform_vec over its input': (M, V, V),
        'func0002f490': 'ray16', 'func0002f560': 'ray',
    }
    bad = 0
    for name, how in tests.items():
        count, first, hits = 0, None, 0
        for i in range(n * (10 if how == 'f' else 4 if how in ('ray', 'ray16') else 1)):
            words = [f2w(rnd(r)) for _ in range(96)]
            args, f12 = how, None
            if how == 'f':
                args, f12 = (), f32(r.choice([r.uniform(-7, 7), r.uniform(-0.01, 0.01), r.uniform(-100, 100),
                                              (r.randrange(-9, 9) + 0.5) * 3.1415927410125732 + r.uniform(-1e-6, 1e-6)]))
            elif how == 'm':
                args, f12 = (0, M), rnd(r)       # the number comes first: the matrix is in a1
            elif how in ('ray', 'ray16'):
                # a triangle, and a line that crosses it about half the time
                tri = [[r.randrange(-300, 300) for _ in range(3)] for _ in range(3)]
                if how == 'ray16':
                    words[0:6] = [((tri[k // 2][0] & 0xFFFF) << 16 | tri[k // 2][1] & 0xFFFF) if k % 2 == 0
                                  else (tri[k // 2][2] & 0xFFFF) << 16 for k in range(6)]
                    t = [BUF, BUF + 8, BUF + 16]
                else:
                    tri = [[f32(x + r.random()) for x in v] for v in tri]
                    words[0:9] = [f2w(x) for v in tri for x in v]
                    t = [BUF, BUF + 12, BUF + 24]
                e1 = [tri[1][k] - tri[0][k] for k in range(3)]
                e2 = [tri[2][k] - tri[0][k] for k in range(3)]
                nrm = [e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]]
                ln = sum(x * x for x in nrm) ** 0.5 or 1.0
                nrm = [x / ln for x in nrm]
                u, v = r.uniform(-0.2, 1), r.uniform(-0.2, 1)
                at = [tri[0][k] + e1[k] * u + e2[k] * v for k in range(3)]
                d = [r.uniform(-400, 400) for _ in range(3)]
                a = [at[k] - d[k] * r.choice([1, 0.5]) for k in range(3)]
                b = [at[k] + d[k] * 0.7 for k in range(3)]
                ll = sum((b[k] - a[k]) ** 2 for k in range(3)) ** 0.5 or 1.0
                for j, vec in enumerate((nrm, a, b, [(b[k] - a[k]) / ll for k in range(3)])):
                    words[12 + 3 * j:15 + 3 * j] = [f2w(f32(x)) for x in vec]
                args = (*t, BUF + 48, BUF + 60, BUF + 72, BUF + 84, W, W + 16)
            for m in (o, p):
                m.mark()
                for k, w in enumerate(words):
                    m.wr(BUF + 4 * k, 4, w)
                for k in range(64):
                    m.wr(W + 4 * k, 4, 0)
            fn = name.split()[0]
            a = o.call(o.symbols[fn], *args, f12=f12)
            b = p.call(p.symbols[fn], *args, f12=f12)
            d = differences(o, p, STACK)
            hits += a[0] == 1
            wrong = f2w(a[1]) != f2w(b[1]) if how == 'f' else a[0] != b[0] if how in ('ray', 'ray16') else False
            if d or wrong:
                count += 1
                first = first or (f12, a, b, d[:3])
        note = f' ({hits} crossings)' if how in ('ray', 'ray16') else ''
        print(f'{name}: ' + (f'{count} DIFFER, first {first}' if count else 'same') + note, flush=True)
        bad += bool(count)
    return bad


def poses(c_elf, path):
    ram = open(path, 'rb').read()
    o, p = machines(c_elf, ram)
    s = o.symbols
    # not the callback the game sets while it poses a character: only the pose
    for m in (o, p):
        m.wr(s['g_ModelJointPositionedFunc'], 4, 0)
    slots, n = o.rd(s['g_ChrSlots'], 4), o.rd(s['g_NumChrSlots'], 4)
    out, rd_, mtx = 0x807C0000, 0x807B0000, 0x807B1000
    done = bad = skipped = 0
    for i in range(n if n < 500 else 0):
        chr_ = slots + i * CHRSIZE
        model = o.rd(chr_ + CHRMODEL, 4)
        if not 0x80000000 < model < 0x80800000 or not o.rd(chr_ + CHRMODEL - 4, 4):
            continue
        res = []
        for m in (o, p):
            m.mark()
            for k in range(0x1000 // 4):
                m.wr(rd_ + 4 * k, 4, 0)
            m.wr(rd_, 4, mtx)
            m.wr(rd_ + 16, 4, out)
            for k, x in enumerate((0.6, 0, -0.8, 0, 0, 1, 0, 0, 0.8, 0, 0.6, 0, 123.4, -56.7, -890.1, 1)):
                m.wr(mtx + 4 * k, 4, f2w(x))
            try:
                res.append(m.call(m.symbols['modelasm00018680'], rd_, model, limit=300000)[0])
            except Fault as e:
                res.append(str(e))
        d = differences(o, p, STACK)
        o.undo(), p.undo()
        if isinstance(res[0], str) and isinstance(res[1], str) and res[0].split(' at ')[0] == res[1].split(' at ')[0]:
            skipped += 1          # not drawn at that moment: its animation frame is not loaded
            continue
        done += 1
        if d or res[0] != res[1]:
            bad += 1
            if bad <= 3:
                print(f'  character {i}, model {model:08x}: returns {res}, {len(d)} words differ: {d[:4]}')
    print(f'{path[-40:]}: {done} characters posed, ' + (f'{bad} DIFFER' if bad else 'all the same') +
          (f' ({skipped} not on screen)' if skipped else ''))
    return bad


def portals(c_elf, path):
    """Each portal of the level, seen by the current player of a dump."""
    o, p = machines(c_elf, open(path, 'rb').read())
    s = o.symbols
    table = o.rd(s['g_BgPortals'], 4)
    n = bad = 0
    while 0x80000000 < table < 0x80800000 and n < 1000 and o.rd(table + 8 * n, 2):
        res = []
        for m in (o, p):
            m.mark()
            for k in range(4 * 41):
                m.wr(0x807B0000 + 4 * k, 4, 0)
            res.append(m.call(m.symbols['portal_convert_coordinates'], n, 0x807B0000, 0x807B0010)[0])
        d = differences(o, p, STACK)
        o.undo(), p.undo()
        if d or res[0] != res[1]:
            bad += 1
            if bad <= 3:
                print(f'  portal {n}: returns {res}, {len(d)} words differ: {d[:4]}')
        n += 1
    print(f'{path[-40:]}: {n} portals, ' + (f'{bad} DIFFER' if bad else 'all the same'))
    return bad


CHRSIZE, CHRMODEL = 0x368, 0x20

if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        c = compile_c([os.path.join(D, 'src/lib', f) for f in ('modelasm_c.c', 'mtx_c.c', 'lib_2f490_c.c')] +
                      [os.path.join(ROOT, 'wii/pd/pd_asm.c')],
                      tmp, 0x60000000, ELF, CFLAGS)
        wrong = helpers(c) + sum(poses(c, f) + portals(c, f) for f in sys.argv[1:])
    sys.exit(bool(wrong))
