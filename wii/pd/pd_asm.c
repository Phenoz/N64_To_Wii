/* Perfect Dark: C for the handwritten assembly that has no C version in the
   decomp (lib/rzip.s, lib/segments.s, lib/vm.s, game/rng2.s,
   game/mtxf2lbulkasm.s, game/portalconv.s, lib/mp3/*.s).

   rng2, mtx_f2l_bulk and portal_convert_coordinates follow the C versions in
   the Perfect Dark PC port (github.com/fgsfdsfgs/perfect_dark, MIT, renamed to
   the decomp's current names); the rest is written from the assembly. */
#include <ultra64.h>
#include "constants.h"
#include "bss.h"
#include "data.h"
#include "types.h"
#include "lib/rzip.h"
#include "lib/rng.h"
#include "game/mtxf2lbulk.h"
#include "game/portalconv.h"

/* ------------------------------------------------------------------------
   lib/rzip.s: Rare's zip, raw deflate behind a header. 0x1173: 0x11 0x73,
   the inflated length in three bytes, then the stream; 0x1172: 0x11 0x72,
   then the stream. rzip_inflate returns the inflated length (0 on error). */

static const u8 *sIn;
static u8 *sOut;
static u32 sBitBuf, sBitCount;
static void *sEnd; /* where the last stream ended (rzip_get_something) */

static u32 bits(u32 n) {
    u32 v;
    while (sBitCount < n) {
        sBitBuf |= (u32) (*sIn++) << sBitCount;
        sBitCount += 8;
    }
    v = sBitBuf & ((1u << n) - 1);
    sBitBuf >>= n;
    sBitCount -= n;
    return v;
}

typedef struct {
    s16 count[16];
    s16 symbol[320];
} Huffman;

static void huff_build(Huffman *h, const u8 *lengths, s32 n) {
    s16 offs[16];
    s32 i;
    for (i = 0; i < 16; i++) h->count[i] = 0;
    for (i = 0; i < n; i++) h->count[lengths[i]]++;
    h->count[0] = 0;
    offs[1] = 0;
    for (i = 1; i < 15; i++) offs[i + 1] = offs[i] + h->count[i];
    for (i = 0; i < n; i++) {
        if (lengths[i] != 0) h->symbol[offs[lengths[i]]++] = i;
    }
}

static s32 huff_decode(const Huffman *h) {
    s32 code = 0, first = 0, index = 0, len;
    for (len = 1; len < 16; len++) {
        s32 count = h->count[len];
        code |= bits(1);
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

static const u16 kLenBase[29] = { 3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                  31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const u8 kLenExtra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const u16 kDistBase[30] = { 1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                   193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const u8 kDistExtra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static Huffman sLit, sDist;

static s32 inflate_codes(void) {
    for (;;) {
        s32 sym = huff_decode(&sLit), len, d;
        if (sym < 0) return 0;
        if (sym < 256) {
            *sOut++ = sym;
            continue;
        }
        if (sym == 256) return 1;
        sym -= 257;
        if (sym >= 29) return 0;
        len = kLenBase[sym] + bits(kLenExtra[sym]);
        sym = huff_decode(&sDist);
        if (sym < 0 || sym >= 30) return 0;
        d = kDistBase[sym] + bits(kDistExtra[sym]);
        while (len-- > 0) {
            *sOut = sOut[-d];
            sOut++;
        }
    }
}

/* One block: 1 more to come, 0 the last, -1 an error. */
static s32 inflate_block(void) {
    u32 last = bits(1), type = bits(2), i;
    u8 lengths[320];

    if (type == 0) {
        u32 len;
        sBitBuf = 0;
        sBitCount = 0;
        len = sIn[0] | (sIn[1] << 8);
        sIn += 4;
        while (len-- > 0) *sOut++ = *sIn++;
    } else if (type == 1) {
        for (i = 0; i < 144; i++) lengths[i] = 8;
        for (; i < 256; i++) lengths[i] = 9;
        for (; i < 280; i++) lengths[i] = 7;
        for (; i < 288; i++) lengths[i] = 8;
        huff_build(&sLit, lengths, 288);
        for (i = 0; i < 30; i++) lengths[i] = 5;
        huff_build(&sDist, lengths, 30);
        if (!inflate_codes()) return -1;
    } else if (type == 2) {
        static const u8 order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
        u32 nlen = bits(5) + 257, ndist = bits(5) + 1, ncode = bits(4) + 4, n = 0;
        for (i = 0; i < 19; i++) lengths[i] = 0;
        for (i = 0; i < ncode; i++) lengths[order[i]] = bits(3);
        huff_build(&sLit, lengths, 19);
        while (n < nlen + ndist) {
            s32 sym = huff_decode(&sLit), rep, val = 0;
            if (sym < 0) return -1;
            if (sym < 16) {
                lengths[n++] = sym;
                continue;
            }
            if (sym == 16) {
                if (n == 0) return -1;
                val = lengths[n - 1];
                rep = 3 + bits(2);
            } else if (sym == 17) {
                rep = 3 + bits(3);
            } else {
                rep = 11 + bits(7);
            }
            while (rep-- > 0 && n < nlen + ndist) lengths[n++] = val;
        }
        huff_build(&sLit, lengths, nlen);
        huff_build(&sDist, lengths + nlen, ndist);
        if (!inflate_codes()) return -1;
    } else {
        return -1;
    }
    return last ? 0 : 1;
}

static s32 inflate_raw(const u8 *src, u8 *dst) {
    s32 r;
    sIn = src;
    sOut = dst;
    sBitBuf = 0;
    sBitCount = 0;
    while ((r = inflate_block()) > 0) {}
    /* Bytes read ahead into the bit buffer were not used. */
    sIn -= sBitCount / 8;
    sEnd = (void *) sIn;
    return r < 0 ? 0 : sOut - dst;
}

bool rzip_is_1173(void *buffer) {
    const u8 *b = buffer;
    return b[0] == 0x11 && b[1] == 0x73;
}

s32 rzip_inflate(void *src, void *dst, void *scratch) {
    const u8 *b = src;
    (void) scratch;
    if (b[0] == 0x11 && b[1] == 0x73) return inflate_raw(b + 5, dst);
    if (b[0] == 0x11 && b[1] == 0x72) return inflate_raw(b + 2, dst);
    return 0;
}

u32 rzip_init(void) {
    return 0;
}

void *rzip_get_something(void) {
    return sEnd;
}

/* ------------------------------------------------------------------------
   lib/segments.s: the linker's segment addresses (N64 values, from the
   original's symbol table) and the boot-time inflater. */
extern u8 _dataSegmentStart, _datazipSegmentRomStart, _inflateSegmentRomStart, _gamezipSegmentRomStart;

u32 seg_get_data_start(void) {
    return (u32) &_dataSegmentStart;
}
u32 seg_get_datazip_rom_start(void) {
    return (u32) &_datazipSegmentRomStart;
}
u32 seg_get_inflate_rom_start(void) {
    return (u32) &_inflateSegmentRomStart;
}
u32 seg_get_inflate_rom_start2(void) {
    return (u32) &_inflateSegmentRomStart;
}
u32 seg_get_gamezips_rom_start(void) {
    return (u32) &_gamezipSegmentRomStart;
}
s32 seg_inflate(void *src, void *dst, void *scratch) {
    (void) scratch;
    return inflate_raw((const u8 *) src + 2, dst);
}

/* ------------------------------------------------------------------------
   lib/vm.s: TLB paging. The Wii build has no paged code (vminit.c returns
   early), so these only need to exist. */
u32 g_VmPhysicalSlots;
u32 *g_VmVirtualToPhysicalTable;
u8 g_VmInitialised;
u32 g_VmZipBuffer;
u32 *g_VmZipTable;

void vm_boot(void) {}
void vm_init_vars(void) {}
void vm_init_vacant(void) {}
void vm_unmap_range(s32 first, s32 last) {
    (void) first;
    (void) last;
}

/* ------------------------------------------------------------------------
   game/rng2.s: a second generator, the same algorithm as random(). */
u64 g_Rng2Seed = 0xab8d9f7781280783ULL;

u32 random2(void) {
    g_Rng2Seed = ((g_Rng2Seed << 63) >> 31 | (g_Rng2Seed << 31) >> 32) ^ (g_Rng2Seed << 44) >> 32;
    g_Rng2Seed = ((g_Rng2Seed >> 20) & 0xfff) ^ g_Rng2Seed;
    return g_Rng2Seed;
}

/* The callers pass 32 bits, in one register: on the N64 the whole seed, with
   its sign. Here a u64 would take that for the upper half and a leftover for
   the lower one. It makes the corners of a destroyed object that share a place
   move together (2026-12-27). */
void rng2_set_seed(u32 seed) {
    g_Rng2Seed = (u64)(s64)(s32)seed + 1;
}

/* ------------------------------------------------------------------------
   game/mtxf2lbulkasm.s: float matrices to fixed-point Mtx, in place. */
extern f32 var8005ef10[2];

void mtx_f2l_bulk(Mtxf *mtx, s32 count) {
    do {
        u32 m00 = (s32) (mtx->m[0][0] * var8005ef10[0]);
        u32 m01 = (s32) (mtx->m[0][1] * var8005ef10[0]);
        u32 m02 = (s32) (mtx->m[0][2] * var8005ef10[0]);
        u32 m03 = (s32) (mtx->m[0][3] * var8005ef10[1]);
        u32 m10 = (s32) (mtx->m[1][0] * var8005ef10[0]);
        u32 m11 = (s32) (mtx->m[1][1] * var8005ef10[0]);
        u32 m12 = (s32) (mtx->m[1][2] * var8005ef10[0]);
        u32 m13 = (s32) (mtx->m[1][3] * var8005ef10[1]);
        u32 m20 = (s32) (mtx->m[2][0] * var8005ef10[0]);
        u32 m21 = (s32) (mtx->m[2][1] * var8005ef10[0]);
        u32 m22 = (s32) (mtx->m[2][2] * var8005ef10[0]);
        u32 m23 = (s32) (mtx->m[2][3] * var8005ef10[1]);
        u32 m30 = (s32) (mtx->m[3][0] * var8005ef10[0]);
        u32 m31 = (s32) (mtx->m[3][1] * var8005ef10[0]);
        u32 m32 = (s32) (mtx->m[3][2] * var8005ef10[0]);
        u32 m33 = (s32) (mtx->m[3][3] * var8005ef10[1]);

        mtx->l[0][0] = (m00 & 0xffff0000) | m01 >> 16;
        mtx->l[0][1] = (m02 & 0xffff0000) | m03 >> 16;
        mtx->l[0][2] = (m10 & 0xffff0000) | m11 >> 16;
        mtx->l[0][3] = (m12 & 0xffff0000) | m13 >> 16;
        mtx->l[1][0] = (m20 & 0xffff0000) | m21 >> 16;
        mtx->l[1][1] = (m22 & 0xffff0000) | m23 >> 16;
        mtx->l[1][2] = (m30 & 0xffff0000) | m31 >> 16;
        mtx->l[1][3] = (m32 & 0xffff0000) | m33 >> 16;
        mtx->l[2][0] = m00 << 16 | (m01 & 0xffff);
        mtx->l[2][1] = m02 << 16 | (m03 & 0xffff);
        mtx->l[2][2] = m10 << 16 | (m11 & 0xffff);
        mtx->l[2][3] = m12 << 16 | (m13 & 0xffff);
        mtx->l[3][0] = m20 << 16 | (m21 & 0xffff);
        mtx->l[3][1] = m22 << 16 | (m23 & 0xffff);
        mtx->l[3][2] = m30 << 16 | (m31 & 0xffff);
        mtx->l[3][3] = m32 << 16 | (m33 & 0xffff);

        mtx++;
        count--;
    } while (count);
}

/* ------------------------------------------------------------------------
   game/portalconv.s: a portal's vertices into screen space, clipped where
   they cross z = 0. */
s32 portal_convert_coordinates(s32 portalnum, s32 *start, struct portalthing2 *things) {
    Mtxf *mtx = g_Vars.currentplayer->worldtoscreenmtx;
    struct portalvertices *pvertices =
        (struct portalvertices *) ((uintptr_t) g_BgPortals + g_BgPortals[portalnum].verticesoffset);
    struct portalthing2 *left;
    struct portalthing2 *right = &things[39];
    bool anybehind = false;
    s32 i;

    for (i = 0; i < pvertices->count; i++) {
        f32 x = pvertices->vertices[i].x;
        f32 y = pvertices->vertices[i].y;
        f32 z = pvertices->vertices[i].z;

        right->coord.x = mtx->m[0][0] * x + mtx->m[1][0] * y + mtx->m[2][0] * z;
        right->coord.y = mtx->m[0][1] * x + mtx->m[1][1] * y + mtx->m[2][1] * z;
        right->coord.z = mtx->m[0][2] * x + mtx->m[1][2] * y + mtx->m[2][2] * z;
        right->coord.x += mtx->m[3][0];
        right->coord.y += mtx->m[3][1];
        right->coord.z += mtx->m[3][2];

        if (right->coord.z < 0.0f) {
            right->behind = false;
        } else {
            right->behind = true;
            anybehind = true;
        }
        right--;
    }

    if (anybehind) {
        s32 numfinalvertices = 0;

        right->coord = things[39].coord;
        right->behind = things[39].behind;
        left = &things[0];

        for (i = 0; i < pvertices->count; i++) {
            s32 value = right[1].behind * 2 + right[0].behind;
            f32 mult;

            if (value == 0 || value == 1) {
                left->coord = right[1].coord;
                left->behind = right[1].behind;
                left++;
                numfinalvertices++;
            }
            if (value == 1 || value == 2) {
                mult = -right[0].coord.z / (right[1].coord.z - right[0].coord.z);
                left->coord.x = (right[1].coord.x - right[0].coord.x) * mult + right[0].coord.x;
                left->coord.y = (right[1].coord.y - right[0].coord.y) * mult + right[0].coord.y;
                left->coord.z = 0.0f;
                left++;
                numfinalvertices++;
            }
            right++;
        }

        *start = 0;
        return numfinalvertices;
    }

    *start = 40 - pvertices->count;
    return pvertices->count;
}
