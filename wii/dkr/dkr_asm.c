/* C versions of the decomp's handwritten assembly that has no C version of
   its own (src/hasm). Written from the assembly, instruction by instruction
   where the result depends on it; struct fields are read at the offsets the
   assembly uses (pointers are 32-bit and big-endian on both machines).
   The tables these use come from the assembly's data (asm_data.py). */
#include "types.h"
#include "structs.h"
#include "math_util.h"
#include "camera.h"
#include "gzip.h"
#include "PR/os_libc.h"

extern u8 gSineTable[];
extern s32 D_8011D644; /* object_models.c: a vertex offset buffer */

typedef u8 *P;
#define S16(p, o) (*(s16 *) ((P) (p) + (o)))
#define S32(p, o) (*(s32 *) ((P) (p) + (o)))
#define U32(p, o) (*(u32 *) ((P) (p) + (o)))
#define PTR(p, o) (*(P *) ((P) (p) + (o)))
#define F32(p, o) (*(f32 *) ((P) (p) + (o)))

/* ------------------------------------------------------------------------
   math_util.s: sine and cosine from a 1025-entry quarter-wave table.
   An angle is 0x10000 per turn; the result is 0x10000 for 1.0. */
static s32 sine(u32 a, int interp) {
    const u16 *table = (const u16 *) gSineTable;
    u32 i;
    s32 v;
    if (a & 0x4000) {
        a ^= 0x7FFF; /* second quarter: mirrored */
    }
    i = (a >> 4) & 0x3FF;
    v = table[i];
    if (interp) {
        u32 d = (u32) ((s32) (table[i + 1] - v) * (s32) (a & 0xF)) >> 3;
        v = (v << 1) + (s32) d;
    } else {
        v <<= 1;
    }
    if (a & 0x8000) {
        v = -v; /* second half turn */
    }
    return v;
}

s32 sins_s16(s16 angle) {
    return sine((u32) (s32) angle, 1);
}
s32 coss_s16(s16 angle) {
    return sine((u32) ((s32) angle + 0x4000), 1);
}
s32 sins_2(s16 angle) {
    return sine((u32) (s32) angle, 0);
}
s32 coss_2(s16 angle) {
    return sine((u32) ((s32) angle + 0x4000), 0);
}
f32 sins_f(s16 angle) {
    return (f32) sins_s16(angle) * 0.0000152587890625f;
}
f32 coss_f(s16 angle) {
    return (f32) coss_s16(angle) * 0.0000152587890625f;
}

/* The direction part of a matrix applied to a vector (the decomp's
   NON_EQUIVALENT C indexes the matrix wrongly). */
void mtxf_transform_dir(MtxF *mf, Vec3f *in, Vec3f *out) {
    f32 x = in->f[0], y = in->f[1], z = in->f[2];
    f32 rx = (x * (*mf)[0][0] + y * (*mf)[1][0]) + z * (*mf)[2][0];
    f32 ry = (x * (*mf)[0][1] + y * (*mf)[1][1]) + z * (*mf)[2][1];
    f32 rz = (x * (*mf)[0][2] + y * (*mf)[1][2]) + z * (*mf)[2][2];
    out->f[0] = rx;
    out->f[1] = ry;
    out->f[2] = rz;
}

/* Computes sines and cosines it never stores: only the last column is
   written. */
void func_80070058(MtxF *mtx, void *rotation) {
    (*mtx)[0][3] = 0.0f;
    (*mtx)[1][3] = 0.0f;
    (*mtx)[2][3] = 0.0f;
    (*mtx)[3][3] = 1.0f;
}

/* A debugger breakpoint: nothing to do here. */
void set_breakpoint(void) {
}

/* ------------------------------------------------------------------------
   obj_animate.s: moves an animated model's vertices to the object's current
   animation frame. Returns 1 when it did. */
static s32 rd16(P p) {
    return (s32) (s16) ((p[0] << 8) | p[1]);
}

s32 obj_animate(Object *objArg) {
    P obj = (P) objArg, inst, model, s1, t5, t6, t7, t3, t2p, base;
    s32 t0, t2, t9, a3, a0, s0, v1, t4, i;
    u32 t8;

    t0 = *(s8 *) (obj + 0x3A);
    if (t0 < 0) {
        t0 = 0;
    }
    t2 = *(s8 *) (PTR(obj, 0x40) + 0x55);
    if (!(t0 < t2)) {
        t0 = t2;
    }
    inst = ((P *) PTR(obj, 0x68))[t0];
    model = PTR(inst, 0);
    if (U32(model, 0x44) == 0) {
        return 0;
    }
    t9 = S16(obj, 0x18);
    a3 = *(s8 *) (obj + 0x3B);
    if (t9 == S16(inst, 0x14) && a3 == S16(inst, 0x10)) {
        return 0;
    }
    if (a3 < 0) {
        a3 = 0;
    }
    t0 = S16(model, 0x48);
    if (!(a3 < t0)) {
        a3 = t0 - 1;
    }
    t2 = 0;
    if (t0 > 0) {
        t2 = S32(PTR(model, 0x44) + a3 * 8, 4) - 2;
    }
    a0 = (s32) ((u32) t9 >> 4);
    if (t2 < a0) {
        t9 = 0;
        a0 = 0;
        S16(inst, 0x10) = -1;
    }
    t0 = S16(inst, 0x10);
    s1 = PTR(inst, 0xC);
    s0 = (a3 == t0) ? S16(inst, 0x12) : -1;
    S16(inst, 0x10) = a3;
    S16(inst, 0x14) = t9;
    S16(inst, 0x12) = a0;
    t8 = (u32) t9 & 0xF;

    if (a0 == 0 || s0 == -1) {
        /* From the frame's base positions. */
        t5 = PTR(model, 0x4C);
        t6 = PTR(PTR(model, 0x44) + a3 * 8, 0) + 0xC;
        t7 = PTR(model, 0x4);
        t3 = t5 + S16(model, 0x24) * 2;
        do {
            s32 idx = S16(t5, 0);
            if (idx != -1) {
                P dst = s1 + idx * 6, src = t6 + idx * 6;
                S16(dst, 0) = S16(t7, 0) + S16(src, 0);
                S16(dst, 2) = S16(t7, 2) + S16(src, 2);
                S16(dst, 4) = S16(t7, 4) + S16(src, 4);
            }
            t5 += 2;
            t7 += 0xA;
        } while (t5 < t3);
        s0 = 0;
    }
    v1 = S16(model, 0x4A);
    t4 = v1 * 3 + 0xC; /* bytes per animation step */
    base = PTR(PTR(model, 0x44) + a3 * 8, 0);

    /* Forward to step a0, adding each step's offsets. */
    if (s0 < a0) {
        t2p = base + (u32) t4 * (u32) (s0 + 2);
        do {
            t6 = t2p;
            t5 = s1;
            t2p += t4;
            t3 = t5 + S16(model, 0x4A) * 6;
            do {
                S16(t5, 0) = S16(t5, 0) + *(s8 *) (t6 + 0);
                S16(t5, 2) = S16(t5, 2) + *(s8 *) (t6 + 1);
                S16(t5, 4) = S16(t5, 4) + *(s8 *) (t6 + 2);
                t5 += 6;
                t6 += 3;
            } while (t5 < t3);
            s0++;
        } while (s0 < a0);
    }
    /* Or back to it, taking them off. */
    if (a0 < s0) {
        t2p = base + (u32) t4 * (u32) (s0 + 2);
        do {
            t2p -= t4;
            t5 = s1;
            s0--;
            t6 = t2p;
            t3 = t5 + S16(model, 0x4A) * 6;
            do {
                S16(t5, 0) = S16(t5, 0) - *(s8 *) (t6 + 0);
                S16(t5, 2) = S16(t5, 2) - *(s8 *) (t6 + 1);
                S16(t5, 4) = S16(t5, 4) - *(s8 *) (t6 + 2);
                t5 += 6;
                t6 += 3;
            } while (t5 < t3);
        } while (a0 < s0);
    }

    /* The fraction of the way to the next step, into the offset buffer. */
    t6 = base + (u32) t4 * (u32) (s0 + 2);
    t5 = (P) D_8011D644;
    t3 = t5 + S16(model, 0x4A) * 6;
    do {
        S16(t5, 0) = (s16) ((u32) ((s32) * (s8 *) (t6 + 0) * (s32) t8) >> 4);
        S16(t5, 2) = (s16) ((u32) ((s32) * (s8 *) (t6 + 1) * (s32) t8) >> 4);
        S16(t5, 4) = (s16) ((u32) ((s32) * (s8 *) (t6 + 2) * (s32) t8) >> 4);
        t5 += 6;
        t6 += 3;
    } while (t5 < t3);

    /* The model's position and angle between this step and the next. */
    t6 = base;
    if (a0 != 0) {
        t6 += (u32) t4 * (u32) (a0 + 1) - 0xC;
    }
    {
        s32 px = rd16(t6 + 0), py = rd16(t6 + 2), pz = rd16(t6 + 4), pr = rd16(t6 + 0xA);
        t6 += t4;
        if (a0 == 0) {
            t6 += t4 - 0xC;
        }
        px += (s32) ((u32) ((rd16(t6 + 0) - px) * (s32) t8) >> 4);
        S16(inst, 0x16) = px;
        py += (s32) ((u32) ((rd16(t6 + 2) - py) * (s32) t8) >> 4);
        S16(inst, 0x18) = py;
        pz += (s32) ((u32) ((rd16(t6 + 4) - pz) * (s32) t8) >> 4);
        S16(inst, 0x1A) = pz;
        pr += (s32) ((u32) ((rd16(t6 + 0xA) - pr) * (s32) t8) >> 4);
        S16(inst, 0x1C) = pr;
    }

    /* Into the other of the instance's two vertex buffers. */
    i = *(s8 *) (inst + 0x1F) ^ 1;
    *(s8 *) (inst + 0x1F) = i;
    t6 = PTR(inst + 4 + i * 4, 0);
    t5 = PTR(model, 0x4C);
    t3 = t5 + S16(model, 0x24) * 2;
    {
        P off = (P) D_8011D644;
        do {
            s32 idx = S16(t5, 0);
            t5 += 2;
            if (idx != -1) {
                P a = s1 + idx * 6, b = off + idx * 6;
                S16(t6, 0) = S16(a, 0) + S16(b, 0);
                S16(t6, 2) = S16(a, 2) + S16(b, 2);
                S16(t6, 4) = S16(a, 4) + S16(b, 4);
            }
            t6 += 0xA;
        } while (t5 < t3);
    }
    return 1;
}

/* ------------------------------------------------------------------------
   obj_shade_fast.s: vertex colours from the model's normals and one light. */
static void shade_batches(P model, P verts, P normals, s32 lx, s32 ly, s32 lz, int shift, s32 ambient, s32 scale,
                          int scaleShift) {
    P t5 = PTR(model, 0x38);
    P end = t5 + S16(model, 0x28) * 12;
    do {
        s32 n = S16(t5, 0xE) - S16(t5, 2);
        if (t5[6] == 0xFF) {
            verts += n * 10;
            if (U32(t5, 8) & 0x8000) {
                normals += n * 6;
            }
        } else {
            do {
                s32 c = S16(normals, 0) * lx + S16(normals, 2) * ly + S16(normals, 4) * lz;
                n--;
                normals += 6;
                c >>= shift;
                if (c <= 0) {
                    c = ambient;
                } else {
                    c = (s32) ((u32) (c * scale) >> scaleShift) + ambient;
                    if (c >= 0x100) {
                        c = 0xFF;
                    }
                }
                c |= c << 8;
                S16(verts, 6) = c;
                S16(verts, 8) = c | 0xFF;
                verts += 10;
            } while (n != 0);
        }
        t5 += 12;
    } while (t5 < end);
}

void obj_shade_fast(ObjectModel *modelArg, Object *objArg, f32 intensity) {
    P model = (P) modelArg, obj = (P) objArg, light = PTR(obj, 0x54);
    s32 level;
    if (light == NULL) {
        return;
    }
    level = (s32) (F32(light, 0) * intensity * 160.0f); /* truncated */
    shade_batches(model, PTR(obj, 0x44), PTR(model, 0x40), S16(light, 0x1C), S16(light, 0x1E), S16(light, 0x20), 11,
                  level, level, 16);
}

void calc_dynamic_lighting_for_object_2(Object *objArg, ObjectModel *modelArg, s16 arg2, f32 intensity) {
    P obj = (P) objArg, model = (P) modelArg, light = PTR(obj, 0x54);
    Vec3f dir;
    MtxF mtx;
    u8 trans[0x18];
    f32 base;
    if (light == NULL) {
        return;
    }
    dir.f[0] = (f32) (S16(light, 0x1C) << 2);
    dir.f[1] = (f32) (S16(light, 0x1E) << 2);
    dir.f[2] = (f32) (S16(light, 0x20) << 2);
    if (arg2 != 0) {
        mtxf_transform_dir(get_projection_matrix_f32(), &dir, &dir);
    }
    /* The object's inverse rotation, without scale or position. */
    bzero(trans, sizeof(trans));
    S16(trans, 0) = -S16(obj, 0);
    S16(trans, 2) = -S16(obj, 2);
    S16(trans, 4) = -S16(obj, 4);
    F32(trans, 8) = 1.0f;
    mtxf_from_inverse_transform(&mtx, (ObjectTransform *) trans);
    mtxf_transform_dir(&mtx, &dir, &dir);
    base = F32(light, 0) * intensity * 255.0f;
    shade_batches(model, PTR(obj, 0x44), PTR(model, 0x40), (s32) dir.f[0], (s32) dir.f[1], (s32) dir.f[2], 7,
                  (s32) (F32(light, 0x28) * base), (s32) (F32(light, 0x2C) * base), 21);
}

/* ------------------------------------------------------------------------
   gzip_asm.s: inflating one deflate block at a time (gzip.c's
   gzip_inflate() calls this until it returns 0, after the last block).
   gzip_inflate_input/output and the bit buffer are gzip.c's. */
extern u8 *gzip_inflate_input;
extern u8 *gzip_inflate_output;
extern u32 gzip_bit_buffer;
extern u32 gzip_num_bits;

static u32 bits(u32 n) {
    u32 v;
    while (gzip_num_bits < n) {
        gzip_bit_buffer |= (u32) (*gzip_inflate_input++) << gzip_num_bits;
        gzip_num_bits += 8;
    }
    v = gzip_bit_buffer & ((1u << n) - 1);
    gzip_bit_buffer >>= n;
    gzip_num_bits -= n;
    return v;
}

typedef struct {
    s16 count[16];   /* codes of each length */
    s16 symbol[320]; /* symbols in code order */
} Huffman;

static void huff_build(Huffman *h, const u8 *lengths, s32 n) {
    s16 offs[16];
    s32 i;
    for (i = 0; i < 16; i++) {
        h->count[i] = 0;
    }
    for (i = 0; i < n; i++) {
        h->count[lengths[i]]++;
    }
    h->count[0] = 0;
    offs[1] = 0;
    for (i = 1; i < 15; i++) {
        offs[i + 1] = offs[i] + h->count[i];
    }
    for (i = 0; i < n; i++) {
        if (lengths[i] != 0) {
            h->symbol[offs[lengths[i]]++] = i;
        }
    }
}

static s32 huff_decode(const Huffman *h) {
    s32 code = 0, first = 0, index = 0, len;
    for (len = 1; len < 16; len++) {
        s32 count = h->count[len];
        code |= bits(1);
        if (code - count < first) {
            return h->symbol[index + (code - first)];
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1; /* not a valid code */
}

static const u16 kLenBase[29] = { 3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                  31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const u8 kLenExtra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const u16 kDistBase[30] = { 1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                   193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const u8 kDistExtra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static void inflate_codes(const Huffman *lit, const Huffman *dist) {
    for (;;) {
        s32 sym = huff_decode(lit);
        if (sym < 256) {
            if (sym < 0) {
                return;
            }
            *gzip_inflate_output++ = sym;
        } else if (sym == 256) {
            return;
        } else {
            s32 len, d;
            sym -= 257;
            if (sym >= 29) {
                return;
            }
            len = kLenBase[sym] + bits(kLenExtra[sym]);
            sym = huff_decode(dist);
            if (sym < 0 || sym >= 30) {
                return;
            }
            d = kDistBase[sym] + bits(kDistExtra[sym]);
            while (len-- > 0) {
                *gzip_inflate_output = gzip_inflate_output[-d];
                gzip_inflate_output++;
            }
        }
    }
}

static Huffman sLit, sDist;

s32 gzip_inflate_block(void) {
    u32 last = bits(1), type = bits(2), i;
    u8 lengths[320];

    if (type == 0) { /* stored: whole bytes */
        u32 len;
        gzip_bit_buffer = 0;
        gzip_num_bits = 0;
        len = gzip_inflate_input[0] | (gzip_inflate_input[1] << 8);
        gzip_inflate_input += 4; /* LEN, NLEN */
        while (len-- > 0) {
            *gzip_inflate_output++ = *gzip_inflate_input++;
        }
    } else if (type == 1) { /* fixed codes */
        for (i = 0; i < 144; i++) lengths[i] = 8;
        for (; i < 256; i++) lengths[i] = 9;
        for (; i < 280; i++) lengths[i] = 7;
        for (; i < 288; i++) lengths[i] = 8;
        huff_build(&sLit, lengths, 288);
        for (i = 0; i < 30; i++) lengths[i] = 5;
        huff_build(&sDist, lengths, 30);
        inflate_codes(&sLit, &sDist);
    } else if (type == 2) { /* dynamic codes */
        static const u8 order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
        u32 nlen = bits(5) + 257, ndist = bits(5) + 1, ncode = bits(4) + 4, n = 0;
        for (i = 0; i < 19; i++) lengths[i] = 0;
        for (i = 0; i < ncode; i++) lengths[order[i]] = bits(3);
        huff_build(&sLit, lengths, 19);
        while (n < nlen + ndist) {
            s32 sym = huff_decode(&sLit), rep, val = 0;
            if (sym < 0) {
                return 0;
            }
            if (sym < 16) {
                lengths[n++] = sym;
                continue;
            }
            if (sym == 16) {
                if (n == 0) {
                    return 0;
                }
                val = lengths[n - 1];
                rep = 3 + bits(2);
            } else if (sym == 17) {
                rep = 3 + bits(3);
            } else {
                rep = 11 + bits(7);
            }
            while (rep-- > 0 && n < nlen + ndist) {
                lengths[n++] = val;
            }
        }
        huff_build(&sLit, lengths, nlen);
        huff_build(&sDist, lengths + nlen, ndist);
        inflate_codes(&sLit, &sDist);
    } else {
        return 0; /* invalid */
    }
    return !last;
}
