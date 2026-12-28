#!/usr/bin/env python3
"""Is the C the port uses for Diddy Kong Racing's handwritten assembly the same?

The decomp has C versions (src/hasm/math_util.c, collision.c, under
NON_MATCHING) of the assembly for vectors, matrices and collisions, and
wii/dkr/dkr_asm.c has the rest (sine tables, model animation, shading). This
runs both, the original's code from the matching build and the C compiled for
the same processor (wii/tools/mipsrun.py), and compares every result bit for
bit: the maths on random numbers, the others on the objects and tracks in
dumps of the original's memory.

    source toolchain/env.sh
    wii/dkr/tests/check_asm_c.py [ram-01640.bin ...]

A dump: a test script with the line "dump <frame>" run by
wii/reference/run-reference.sh with N64RT_DUMP_DIR=<folder>. Not in the
repository: it is the game's memory.
"""
import os
import random
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
sys.path.insert(0, os.path.join(ROOT, 'wii/tools'))
from mipsrun import Machine, Fault, compile_c, differences, f2w, f32, s16, w2f  # noqa: E402

D = os.path.join(ROOT, 'dkr-decomp')
ELF = os.path.join(D, 'build/dkr.us.v80.elf')
CFLAGS = [f'-I{D}/{i}' for i in ('', 'include', 'include/libc', 'include/PR', 'include/sys', 'assets', 'src', 'libultra',
                                 'libultra/src/gu', 'libultra/src/libc', 'src/hasm', 'src/hasm/ido')] + (
    '-DTARGET_WII -D_LANGUAGE_C -D_FINALROM -DNDEBUG -DTARGET_N64 -DF3DDKR_GBI -DVERSION_us_v80 '
    '-DBUILD_VERSION=VERSION_G -DBUILD_VERSION_STRING="2.0G" -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DNON_MATCHING=1 '
    '-DAVOID_UB=1 -std=gnu99 -funsigned-char -ftrivial-auto-var-init=zero').split()
BUF = 0x80700000
OUT = BUF + 0x400
STACK = (0x807E0000, 0x80800000)


def machines(c_elf, ram):
    o, p = Machine(), Machine()
    for m in (o, p):
        m.load_ram(bytes(0x800000))
        m.load_elf(ELF, only=lambda a: 0x80000000 <= a < 0x8012D9B0)      # not its assets
        if ram:
            m.load_ram(ram)
    p.load_elf(c_elf)
    return o, p


def both(o, p, name, args, setup=None, f12=None, f14=None, limit=400000):
    """What the two return and the memory they leave different; memory as before afterwards."""
    res = []
    for m in (o, p):
        m.mark()
        if setup:
            setup(m)
        try:
            res.append(m.call(m.symbols[name], *args, f12=f12, f14=f14, limit=limit))
        except Fault as e:
            res.append(str(e).split(' at ')[0])
    d = differences(o, p, STACK)
    o.undo(), p.undo()
    return res[0], res[1], d


def maths(c_elf, n=400):
    r = random.Random(1)
    o, p = machines(c_elf, None)
    num = lambda: f32(r.uniform(-1, 1) * 10 ** r.choice([-2, 0, 0, 1, 3]))
    ang = lambda: r.choice([r.randrange(-0x8000, 0x8000), r.randrange(-0x8000, 0x8000), 0, 0x4000, -0x8000, -0x4000])
    W = lambda x: f2w(f32(x))
    M, V, T = BUF, BUF + 0x40, BUF + 0x80

    def floats(m, a, xs):
        for k, x in enumerate(xs):
            m.wr(a + 4 * k, 4, f2w(x))

    def shorts(m, a, xs):
        for k, x in enumerate(xs):
            m.wr(a + 2 * k, 2, x)

    tests = {
        # name: arguments, what is compared (v = returned integer, f = float, '' = memory only)
        'mtxf_to_mtxs': (lambda: (M, OUT), ''), 'mtxf_transform_dir': (lambda: (M, V, OUT), ''),
        'mtxf_transform_point': (lambda: (M, W(num()), W(num()), W(num()), OUT, OUT + 4, OUT + 8), ''),
        'mtxf_mul': (lambda: (M, V, OUT), ''), 'mtxf_to_mtx': (lambda: (M, OUT), ''),
        'rand_range': (lambda: tuple(sorted((r.randrange(-500, 500), r.randrange(-500, 500)))), 'v'),
        'vec3s_reflect': (lambda: (T, T + 6), ''), 'mtxs_transform_dir': (lambda: (T + 0x20, T), ''),
        'mtxf_from_transform': (lambda: (OUT, T), ''), 'mtxf_from_inverse_transform': (lambda: (OUT, T), ''),
        # (the original reads one element through a3, where its only caller has left the matrix)
        'mtxf_scale_y': (lambda: (M, W(num()), 0, M), ''),
        'mtxf_translate_y': (lambda: (M, W(num())), ''),
        'func_80070058': (lambda: (OUT, T), ''),
        'mtxf_billboard': (lambda: (OUT, ang(), W(num()), W(num())), ''),
        'vec3s_rotate_rpy': (lambda: (T, T + 0x20), ''), 'vec3f_rotate': (lambda: (T, V), ''),
        'vec3f_rotate_ypr': (lambda: (T, V), ''), 'vec3f_rotate_py': (lambda: (T, V), ''),
        'tri2d_xz_contains_point': (lambda: (r.randrange(-300, 300), r.randrange(-300, 300), T + 0x20, T + 0x26, T + 0x2C), 'v'),
        'mtxf_from_translation': (lambda: (OUT, W(num()), W(num()), W(num())), ''),
        'mtxf_from_scale': (lambda: (OUT, W(num()), W(num()), W(num())), ''),
        'atan2s': (lambda: r.choice([(r.randrange(-3000, 3000), r.randrange(-3000, 3000)), (0, r.randrange(-9, 9)),
                                     (r.randrange(-9, 9), 0), (r.randrange(-99, 99),) * 2,
                                     (r.randrange(-1 << 26, 1 << 26), r.randrange(-1 << 26, 1 << 26))]), 'v'),
        'sins_s16': (lambda: (ang(),), 'v'), 'coss_s16': (lambda: (ang(),), 'v'),
        'sins_2': (lambda: (ang(),), 'v'), 'coss_2': (lambda: (ang(),), 'v'),
        'sins_f': (lambda: (ang(),), 'f'), 'coss_f': (lambda: (ang(),), 'f'),
        'arctan2_f': ('ff', 'v'), 'area_triangle_2d': ('area', 'f'),
    }
    bad = 0
    for name, (args, cmp) in tests.items():
        if name not in o.symbols or name not in p.symbols:
            print(f'{name}: not in the {"original" if name not in o.symbols else "C"}')
            continue
        count, first = 0, None
        for _ in range(n):
            f12 = f14 = None
            if args == 'ff':
                a, f12, f14 = (), num(), num()
            elif args == 'area':
                f12, f14 = f32(r.uniform(-900, 900)), f32(r.uniform(-900, 900))
                a = (0, 0) + tuple(W(r.uniform(-900, 900)) for _ in range(4))
            else:
                a = args()
            fl = [num() for _ in range(32)]
            sh = [r.randrange(-300, 300) for _ in range(64)]
            for k in range(3):
                sh[k] = ang()
            if name == 'vec3s_reflect':
                sh[3:6] = [r.randrange(-8192, 8192) for _ in range(3)]

            def setup(m):
                floats(m, BUF, fl)
                shorts(m, T, sh)
                if name in ('mtxf_from_transform', 'mtxf_from_inverse_transform'):
                    floats(m, T + 8, fl[:4])

            x, y, d = both(o, p, name, a, setup, f12, f14)
            same = x == y if isinstance(x, str) or isinstance(y, str) else (
                x[0] == y[0] if cmp == 'v' else f2w(x[1]) == f2w(y[1]) if cmp == 'f' else True)
            if d or not same:
                count += 1
                first = first or (a, f12, f14, x, y, d[:3])
        print(f'{name}: ' + (f'{count} of {n} DIFFER, first {first}' if count else 'same'), flush=True)
        bad += bool(count)
    return bad


def track(c_elf, path):
    """The objects of a dump animated and shaded, and moved against the track."""
    r = random.Random(2)
    o, p = machines(c_elf, open(path, 'rb').read())
    s = o.symbols
    listed, n = o.rd(s['gObjPtrList'], 4), o.rd(s['gObjectCount'], 4)
    objs = [o.rd(listed + 4 * i, 4) for i in range(n)] if 0 < n < 600 and listed >> 24 == 0x80 else []
    tally = {}

    def note(what, x, y, d, info):
        t = tally.setdefault(what, [0, 0, 0, ''])
        if isinstance(x, str) and x == y:
            t[2] += 1
            return
        t[0] += 1
        if x != y or d:
            t[1] += 1
            t[3] = t[3] or f'{info}: {x} {y}, {len(d)} words, {d[:3]}'

    for i, ob in enumerate(objs):
        if ob >> 24 != 0x80:
            continue
        for step in (0, 1, 7):
            frame = s16(o.rd(ob + 0x18, 2)) + step
            x, y, d = both(o, p, 'obj_animate', (ob,), lambda m: m.wr(ob + 0x18, 2, frame))
            note('obj_animate', *(v if isinstance(v, str) else v[0] for v in (x, y)), d, (i, step))
        inst = o.rd(o.rd(ob + 0x68, 4), 4) if o.rd(ob + 0x68, 4) >> 24 == 0x80 else 0
        model = o.rd(inst, 4) if inst >> 24 == 0x80 else 0
        if model >> 24 == 0x80 and o.rd(ob + 0x54, 4) >> 24 == 0x80:
            for light in (1.0, 0.63):
                x, y, d = both(o, p, 'obj_shade_fast', (model, ob, f2w(light)))
                note('obj_shade_fast', *(v if isinstance(v, str) else 0 for v in (x, y)), d, (i, light))
                x, y, d = both(o, p, 'calc_dynamic_lighting_for_object_2', (ob, model, step & 1, f2w(light)))
                note('calc_dynamic_lighting', *(v if isinstance(v, str) else 0 for v in (x, y)), d, (i, light))
    # generate_collision_candidates lists the triangles near the points, resolve_collisions moves the targets
    Oa, Ta, Ra, Sa, Na = BUF, BUF + 0x40, BUF + 0x80, BUF + 0x90, BUF + 0xA0
    hits = 0
    for i in range(400 if objs else 0):
        ob = r.choice(objs)
        if ob >> 24 != 0x80:
            continue
        at = [w2f(o.rd(ob + 0xC + 4 * k, 4)) for k in range(3)]
        if not all(abs(v) < 20000 for v in at):
            continue
        k = r.choice([1, 1, 4])
        org = [[f32(at[0] + r.uniform(-60, 60)), f32(at[1] + r.uniform(0, 40)), f32(at[2] + r.uniform(-60, 60))] for _ in range(k)]
        tgt = [[f32(v[0] + r.uniform(-40, 40)), f32(v[1] + r.uniform(-60, 5)), f32(v[2] + r.uniform(-40, 40))] for v in org]
        rad = [f32(r.uniform(1, 25)) for _ in range(k)]
        res = []
        for m in (o, p):
            m.mark()
            for j in range(k):
                for c in range(3):
                    m.wr(Oa + 12 * j + 4 * c, 4, f2w(org[j][c]))
                    m.wr(Ta + 12 * j + 4 * c, 4, f2w(tgt[j][c]))
                m.wr(Ra + 4 * j, 4, f2w(rad[j]))
            m.wr(Na, 4, 0), m.wr(Sa, 4, 0xFFFFFFFF)
            try:
                m.call(m.symbols['generate_collision_candidates'], k, Oa, Ta, -1)
                v = m.call(m.symbols['resolve_collisions'], Oa, Ta, Ra, Sa, k, Na)[0]
                hits += m.rd(Na, 4) != 0
                res.append(v)
            except Fault as e:
                res.append(str(e).split(' at ')[0])
        d = differences(o, p, STACK)
        o.undo(), p.undo()
        note('collisions', *res, d, (i, k, org, tgt, rad))
    if objs:
        tally.setdefault('collisions', [0, 0, 0, ''])[3] += f' ({hits // 2} hit something)'
    bad = 0
    for what, (done, wrong, skipped, info) in tally.items():
        print(f'{path[-40:]}: {what}: {done} compared, ' + (f'{wrong} DIFFER, first ' if wrong else 'all the same') + info[:600] +
              (f' ({skipped} not possible)' if skipped else ''), flush=True)
        bad += bool(wrong)
    return bad


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        c = compile_c([os.path.join(D, 'src/hasm/math_util.c'), os.path.join(D, 'src/hasm/collision.c'),
                       os.path.join(ROOT, 'wii/dkr/dkr_asm.c')], tmp, 0x60000000, ELF, CFLAGS)
        wrong = maths(c) + sum(track(c, f) for f in sys.argv[1:])
    sys.exit(bool(wrong))
