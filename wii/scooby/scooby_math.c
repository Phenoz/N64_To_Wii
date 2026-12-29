/* Scooby-Doo! Classic Creep Capers: C for the routines the game has as MIPS
   assembly only (scooby-decomp/matching/asm): fixed-point matrices, the heap,
   the searches for objects near a point, decompression, memory and 64-bit
   helpers. wii/tools/shadow checks them against the original's code. */
#include "common.h"
#include "basis.h"
#include "heap.h"
#include "scene_query.h"

void *memset(void *, int, u32);
void *memmove(void *, const void *, u32);
int memcmp(const void *, const void *, u32);

/* ---- Q12 matrices ------------------------------------------------------ */

/* Rows of four words, the fourth of each unused. Products keep their low 32
   bits; a sum is brought back to Q12 rounding toward zero. */
#define Q12(x) ((s32)(x) / 4096)
#define DOT(ax, ay, az, bx, by, bz) \
    ((s32)((u32)(ax) * (u32)(bx) + (u32)(ay) * (u32)(by) + (u32)(az) * (u32)(bz)))

typedef struct {
    s16 sine, cosine;
} SinCos;
extern SinCos gSinCosTableQ12[];

/* The inputs are read before the output is written: they may be the same vector. */
void transform_q12(Basis *m, Vector3 *in, Vector3 *out) {
    s32 x = in->x, y = in->y, z = in->z;
    s32 a = DOT(x, y, z, m->row[0][0], m->row[0][1], m->row[0][2]);
    s32 b = DOT(x, y, z, m->row[1][0], m->row[1][1], m->row[1][2]);
    s32 c = DOT(x, y, z, m->row[2][0], m->row[2][1], m->row[2][2]);
    out->x = Q12(a);
    out->y = Q12(b);
    out->z = Q12(c);
}
void transform_unscaled(Basis *m, Vector3 *in, Vector3 *out) {
    s32 x = in->x, y = in->y, z = in->z;
    s32 a = DOT(x, y, z, m->row[0][0], m->row[0][1], m->row[0][2]);
    s32 b = DOT(x, y, z, m->row[1][0], m->row[1][1], m->row[1][2]);
    s32 c = DOT(x, y, z, m->row[2][0], m->row[2][1], m->row[2][2]);
    out->x = a;
    out->y = b;
    out->z = c;
}
/* The wide one adds up 64 bits and rounds down. */
#define WIDE(x, y, z, r) ((s64)(x) * (r)[0] + (s64)(y) * (r)[1] + (s64)(z) * (r)[2])
void transform_wide_q12(Basis *m, Vector3 *in, Vector3 *out) {
    s32 x = in->x, y = in->y, z = in->z;
    s64 a = WIDE(x, y, z, m->row[0]), b = WIDE(x, y, z, m->row[1]), c = WIDE(x, y, z, m->row[2]);
    out->x = (s32)(a >> 12);
    out->y = (s32)(b >> 12);
    out->z = (s32)(c >> 12);
}

void multiply_basis_q12(Basis *l, Basis *r, Basis *out) {
    s32 t[3][3];
    int i, j;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++)
            t[i][j] = Q12(DOT(l->row[i][0], l->row[i][1], l->row[i][2], r->row[0][j], r->row[1][j], r->row[2][j]));
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++) out->row[i][j] = t[i][j];
}
/* The bases, then the right one's position through the left one (as it is
   after the first store, if they are the same matrix). In X's sum the
   original takes the second product's low word for its high word as well. */
void compose_affine_q12(Basis *l, Basis *r, Basis *out) {
    s32 x, y, z;
    s64 sum;
    u32 low;
    multiply_basis_q12(l, r, out);
    x = r->row[3][0];
    y = r->row[3][1];
    z = r->row[3][2];
    low = (u32)y * (u32)l->row[0][1];
    sum = (s64)x * l->row[0][0] + (s64)(((u64)low << 32) | low) + (s64)z * l->row[0][2];
    {
        s32 b0 = l->row[1][0], b1 = l->row[1][1], b2 = l->row[1][2];
        out->row[3][0] = (s32)(sum >> 12) + l->row[3][0];
        sum = (s64)x * b0 + (s64)y * b1 + (s64)z * b2;
        b0 = l->row[2][0];
        out->row[3][1] = (s32)(sum >> 12) + l->row[3][1];
        sum = (s64)x * b0 + (s64)y * l->row[2][1] + (s64)z * l->row[2][2];
        out->row[3][2] = (s32)(sum >> 12) + l->row[3][2];
    }
}

void transpose_basis(Basis *in, Basis *out) {
    s32 a = in->row[0][0], b = in->row[0][1], c = in->row[0][2];
    s32 d = in->row[1][0], e = in->row[1][1], f = in->row[1][2];
    s32 g = in->row[2][0], h = in->row[2][1], i = in->row[2][2];
    out->row[0][0] = a;
    out->row[1][0] = b;
    out->row[2][0] = c;
    out->row[0][1] = d;
    out->row[1][1] = e;
    out->row[2][1] = f;
    out->row[0][2] = g;
    out->row[1][2] = h;
    out->row[2][2] = i;
}
void diagonal_scale_basis(Vector3 *scale, Basis *out) {
    s32 x = scale->x, y = scale->y, z = scale->z;
    out->row[0][0] = x;
    out->row[0][1] = out->row[0][2] = out->row[1][0] = 0;
    out->row[1][1] = y;
    out->row[1][2] = out->row[2][0] = out->row[2][1] = 0;
    out->row[2][2] = z;
}
void square_components(Vector3 *v, Vector3 *out) {
    u32 x = v->x, y = v->y, z = v->z;
    out->x = x * x;
    out->y = y * y;
    out->z = z * z;
}

/* Rx Ry Rz, with a path of its own for each angle that is 0 (they round
   differently from the general one). A turn is 4096. */
void euler_rotation_q12(Vector3 *angles, Basis *out) {
    u32 ax = angles->x & 4095, ay = angles->y & 4095, az = angles->z & 4095;
    s32 sx = gSinCosTableQ12[ax].sine, cx = gSinCosTableQ12[ax].cosine;
    s32 sy = gSinCosTableQ12[ay].sine, cy = gSinCosTableQ12[ay].cosine;
    s32 sz = gSinCosTableQ12[az].sine, cz = gSinCosTableQ12[az].cosine;
    s32 (*m)[4] = out->row;
    if (ax && ay && az) {
        s32 t = (sx * sy + 2048) >> 12;
        m[0][0] = Q12(cy * cz);
        m[0][1] = Q12(-cy * sz);
        m[0][2] = sy;
        m[1][0] = Q12(t * cz + cx * sz);
        m[1][1] = Q12(-t * sz + cx * cz);
        m[1][2] = Q12(-sx * cy);
        t = (cx * sy + 2048) >> 12;
        m[2][0] = Q12(-t * cz + sx * sz);
        m[2][1] = Q12(t * sz + sx * cz);
        m[2][2] = Q12(cx * cy);
    } else if (ax && ay) {
        m[0][0] = cy;
        m[0][1] = 0;
        m[0][2] = sy;
        m[1][0] = Q12(sx * sy);
        m[1][1] = cx;
        m[1][2] = Q12(-sx * cy);
        m[2][0] = Q12(-cx * sy);
        m[2][1] = sx;
        m[2][2] = Q12(cx * cy);
    } else if (ax && az) {
        m[0][0] = cz;
        m[0][1] = -sz;
        m[0][2] = 0;
        m[1][0] = Q12(cx * sz);
        m[1][1] = Q12(cx * cz);
        m[1][2] = -sx;
        m[2][0] = Q12(sx * sz);
        m[2][1] = Q12(sx * cz);
        m[2][2] = cx;
    } else if (ax) {
        m[0][0] = 4096;
        m[0][1] = m[0][2] = m[1][0] = m[2][0] = 0;
        m[1][1] = cx;
        m[1][2] = -sx;
        m[2][1] = sx;
        m[2][2] = cx;
    } else if (ay && az) {
        m[0][0] = Q12(cy * cz);
        m[0][1] = Q12(-cy * sz);
        m[0][2] = sy;
        m[1][0] = sz;
        m[1][1] = cz;
        m[1][2] = 0;
        m[2][0] = Q12(-sy * cz);
        m[2][1] = Q12(sy * sz);
        m[2][2] = cy;
    } else if (ay) {
        m[0][0] = cy;
        m[0][1] = m[1][0] = m[1][2] = m[2][1] = 0;
        m[0][2] = sy;
        m[1][1] = 4096;
        m[2][0] = -sy;
        m[2][2] = cy;
    } else if (az) {
        m[0][0] = cz;
        m[0][1] = -sz;
        m[1][0] = sz;
        m[1][1] = cz;
        m[0][2] = m[1][2] = m[2][0] = m[2][1] = 0;
        m[2][2] = 4096;
    } else {
        m[0][0] = m[1][1] = m[2][2] = 4096;
        m[0][1] = m[0][2] = m[1][0] = m[1][2] = m[2][0] = m[2][1] = 0;
    }
}
void scaled_rotation_q12(Vector3 *angles, Vector3 *scale, Basis *out) {
    s32 k[3];
    int i, j;
    euler_rotation_q12(angles, out);
    k[0] = scale->x;
    k[1] = scale->y;
    k[2] = scale->z;
    for (j = 0; j < 3; j++) {
        if (k[j] == 4096) continue;
        for (i = 0; i < 3; i++) out->row[i][j] = Q12((s32)((u32)k[j] * (u32)out->row[i][j]));
    }
}

/* value * numerator / denominator, through a 32-bit fraction the original
   works out bit by bit. A ratio of exactly one gives the value itself. */
s32 scale_by_fraction(s32 value, s32 numerator, s32 denominator) {
    s32 sign = numerator ^ denominator ^ value, result;
    u32 v = value, n = numerator, d = denominator, fraction = 0;
    int i;
    if (numerator == denominator) return value;
    if (value < 0) v = -v;
    if (numerator < 0) n = -n;
    if (denominator < 0) d = -d;
    for (i = 0; i < 32; i++) {
        u32 left;
        n <<= 1;
        left = n - d;
        fraction <<= 1;
        if ((s32)left >= 0) {
            fraction |= 1;
            n = left;
        }
    }
    result = (s32)(((u64)v * fraction) >> 32);
    return sign < 0 ? -result : result;
}

/* ---- Matrices for the RSP ----------------------------------------------- */

/* Whole parts in the first 32 bytes, fractions in the second. Q12 values are
   made Q16 (x << 4). */
static void pack_row(u32 *out, u32 x, u32 y, u32 z, u32 w) {
    out[0] = (x & 0xFFFF0000u) | (y >> 16);
    out[1] = (z & 0xFFFF0000u) | (w >> 16);
    out[8] = (x << 16) | (y & 0xFFFF);
    out[9] = (z << 16) | (w & 0xFFFF);
}
#define ROW(m, i) (((s32 *)(m))[i] << 4)
void pack_basis(Basis *m, void *matrix) {
    u32 *out = matrix;
    int i;
    for (i = 0; i < 3; i++) pack_row(out + 2 * i, ROW(m, i), ROW(m, 4 + i), ROW(m, 8 + i), 0);
}
void pack_translation(Vector3 *v, void *matrix) {
    pack_row((u32 *)matrix + 6, v->x << 4, v->y << 4, v->z << 4, 0x10000);
}
void pack_affine_matrix(Basis *m, void *matrix) {
    pack_basis(m, matrix);
    pack_row((u32 *)matrix + 6, ROW(m, 12), ROW(m, 13), ROW(m, 14), 0x10000);
}
void pack_homogeneous_matrix(Basis *m, void *matrix) {
    u32 *out = matrix;
    int i;
    for (i = 0; i < 3; i++) pack_row(out + 2 * i, ROW(m, i), ROW(m, 4 + i), ROW(m, 8 + i), ROW(m, 4 * i + 3));
    pack_row(out + 6, ROW(m, 12), ROW(m, 13), ROW(m, 14), ROW(m, 15));
}
void pack_fixed_matrix(f32 m[4][4], void *matrix) {
    u32 *out = matrix;
    int i;
    for (i = 0; i < 4; i++)
        pack_row(out + 2 * i, (s32)(m[i][0] * 65536.0f), (s32)(m[i][1] * 65536.0f), (s32)(m[i][2] * 65536.0f),
                 (s32)(m[i][3] * 65536.0f));
}
/* The position goes into both matrices, the rest from the first to the second. */
void copy_with_translation(Vector3 *position, u32 *src, void *matrix) {
    u32 *out = matrix;
    u32 x = position->x << 4, y = position->y << 4, z = position->z << 4;
    int i;
    pack_row(src + 6, x, y, z, 0x10000);
    pack_row(out + 6, x, y, z, 0x10000);
    for (i = 0; i < 6; i++) out[i] = src[i];
    for (i = 8; i < 14; i++) out[i] = src[i];
}

/* ---- The heap ------------------------------------------------------------ */

/* A free list in address order; a block in use holds its caller's address
   where a free one holds the next. The callers mask the interrupts. */
#define BLOCK_BYTES(size) ((((size) + 31) >> 4) << 4)
#define CALLER ((HeapBlock *)__builtin_return_address(0))

void *heap_take_low(u32 size) {
    HeapBlock *block = gHeapFreeList, *previous = NULL, *next, *rest;
    s32 left;
    size = BLOCK_BYTES(size);
    for (; block != NULL; previous = block, block = next) {
        next = block->next;
        left = block->size - size;
        if (left < 0) continue;
        gHeapAllocationCount++;
        block->size = size;
        block->next = CALLER;
        if (left != 0) {
            rest = (HeapBlock *)((u8 *)block + size);
            rest->size = left;
            rest->next = next;
            next = rest;
        }
        if (previous != NULL) previous->next = next;
        else gHeapFreeList = next;
        return block + 1;
    }
    return NULL;
}
void *heap_take_high(u32 size) {
    HeapBlock *block = gHeapFreeList, *previous = NULL, *found = NULL, *before = NULL, *next = NULL;
    s32 left = 0;
    size = BLOCK_BYTES(size);
    for (; block != NULL; previous = block, block = block->next) {
        if ((s32)(block->size - size) < 0) continue;
        found = block;
        before = previous;
        next = block->next;
        left = block->size - size;
    }
    if (found == NULL) return NULL;
    gHeapAllocationCount++;
    if (left != 0) {
        found->size = left;
        found = (HeapBlock *)((u8 *)found + left);
    } else if (before != NULL) {
        before->next = next;
    } else {
        gHeapFreeList = next;
    }
    found->size = size;
    found->next = CALLER;
    return found + 1;
}
void heap_return_block(void *allocation) {
    HeapBlock *block = (HeapBlock *)allocation - 1, *lower = NULL, *upper = gHeapFreeList;
    u32 size = block->size;
    gHeapAllocationCount--;
    while (upper != NULL && (s32)((u32)upper - (u32)block) <= 0) {
        lower = upper;
        upper = upper->next;
    }
    block->next = upper;
    if (lower == NULL) {
        gHeapFreeList = block;
    } else {
        lower->next = block;
        if ((u8 *)lower + lower->size == (u8 *)block) {
            size += lower->size;
            lower->size = size;
            lower->next = upper;
            block = lower;
        }
    }
    if (upper != NULL && (u8 *)block + size == (u8 *)upper) {
        block->next = upper->next;
        block->size = size + upper->size;
    }
}
u32 heap_free_bytes(void) {
    HeapBlock *block;
    u32 bytes = 0;
    for (block = gHeapFreeList; block != NULL; block = block->next) bytes += block->size - 16;
    return bytes;
}
HeapBlock *heap_check_blocks(void) {
    HeapBlock *block = gHeapBase, *end = (HeapBlock *)((u8 *)block + gHeapSizeBytes);
    while (block != end) {
        HeapBlock *next = (HeapBlock *)((u8 *)block + block->size);
        if (((u32)block->next & 3) || (block->size & 3) || (s32)((u32)end - (u32)next) < 0) return block;
        block = next;
    }
    return NULL;
}
void heap_fill(void *dest, u32 size, u32 value) { memset(dest, (u8)value, size); }

/* ---- Objects near a point ------------------------------------------------ */

/* A sphere against one round the object. From a combined radius of 65536 on
   the square does not fit 32 bits and the box alone decides. */
static inline int in_sphere(u32 range, u32 dx, u32 dy, u32 dz) {
    return (range >> 16) != 0 || dx * dx + dy * dy + dz * dz < range * range;
}
static inline s32 distance(s32 a, s32 b) {
    s32 d = a - b;
    return d < 0 ? -d : d;
}
#define WORD(p, at) (*(s32 *)((u8 *)(p) + (at)))
#define LINK(p, at) (*(SceneObject **)((u8 *)(p) + (at)))
enum { OBJECT_X = 12, OBJECT_Y = 16, OBJECT_Z = 20, OBJECT_RADIUS = 60, OBJECT_RESULT = 136 };

static inline SceneObject *query_chain(SceneObject *object, Vector3 *point, u32 radius, SceneObject *head,
                                       s32 single, int link) {
    s32 x, y, z;
    if (object == NULL) return head;
    x = point->x;
    y = point->y;
    z = point->z;
    do {
        s32 range = WORD(object, OBJECT_RADIUS) + radius;
        SceneObject *next = LINK(object, link);
        s32 dx = distance(x, WORD(object, OBJECT_X));
        if (range - dx > 0) {
            s32 dz = distance(z, WORD(object, OBJECT_Z));
            if (range - dz > 0) {
                s32 dy = distance(y, WORD(object, OBJECT_Y));
                if (range - dy > 0 && in_sphere(range, dx, dy, dz)) {
                    LINK(object, OBJECT_RESULT) = head;
                    head = object;
                    if (single) break;
                }
            }
        }
        object = next;
    } while (object != NULL);
    return head;
}
SceneObject *object_query_list(SceneObject *first, Vector3 *point, u32 radius, SceneObject *head, s32 single) {
    return query_chain(first, point, radius, head, single, 96);
}
SceneObject *object_query_secondary_list(SceneObject *first, Vector3 *point, u32 radius, SceneObject *head, s32 single) {
    return query_chain(first, point, radius, head, single, 104);
}

/* The index: strips sorted by X, each with its objects sorted by Z. */
SceneObject *object_query_index(ObjectIndex *index, Vector3 *point, u32 radius, SceneObject *head) {
    ObjectStrip *strip = index->strips, *end = index->end, *high = end;
    s32 x = point->x, y = point->y, z = point->z;
    s32 first = (s32)(x - radius - index->maxRadius) >> 15, last = (s32)(x + radius + index->maxRadius) >> 15;
    s32 near = z - radius - index->maxRadius, far = z + radius + index->maxRadius;
    while (strip < high) {
        ObjectStrip *middle = strip + (high - strip) / 2;
        if (middle->strip - first >= 0) high = middle;
        else strip = middle + 1;
    }
    for (; strip != end && strip->strip - last <= 0; strip++) {
        ObjectEntry *entry = strip->begin, *stop = strip->end, *top = stop;
        while (entry < top) {
            ObjectEntry *middle = entry + (top - entry) / 2;
            if (middle->z - near >= 0) top = middle;
            else entry = middle + 1;
        }
        for (; entry != stop && entry->z - far < 0; entry++) {
            SceneObject *object = entry->object;
            s32 dx = distance(x, WORD(object, OBJECT_X)), dy = distance(y, WORD(object, OBJECT_Y));
            s32 dz = distance(z, entry->z), range = WORD(object, OBJECT_RADIUS) + radius;
            if (dx - range >= 0 || dy - range >= 0 || dz - range >= 0 || !in_sphere(range, dx, dy, dz)) continue;
            LINK(object, OBJECT_RESULT) = head;
            head = object;
        }
    }
    return head;
}

/* ---- Decompression and memory --------------------------------------------- */

void decode_yay0(const void *source, void *destination) {
    const u8 *src = source;
    u8 *dst = destination;
    const u32 *mask = (const u32 *)(src + 16);
    const u8 *pairs = src + *(const u32 *)(src + 8), *bytes = src + *(const u32 *)(src + 12);
    u8 *end = dst + *(const u32 *)(src + 4);
    u32 bits = 0;
    int left = 0;
    do {
        if (left == 0) {
            bits = *mask++;
            left = 32;
        }
        if (bits & 0x80000000u) {
            *dst++ = *bytes++;
        } else {
            u32 p = (pairs[0] << 8) | pairs[1], n = p >> 12;
            const u8 *from = dst - (p & 0xFFF) - 1;
            pairs += 2;
            n = n ? n + 2 : *bytes++ + 18u;
            while (n--) *dst++ = *from++;
        }
        bits <<= 1;
        left--;
    } while (dst != end);
}

void clear_bytes(void *buffer, s32 size) {
    if (size > 0) memset(buffer, 0, size);
}
void *copy_memory_blocks(const void *src, void *dst, s32 count) { return memmove(dst, src, count); }
s32 compare_memory_blocks(const void *a, const void *b, s32 count) {
    return count > 0 && memcmp(a, b, count) != 0;
}

u64 unsigned_long_quotient(u64 a, u64 b) { return a / b; }
u64 unsigned_long_remainder(u64 a, u64 b) { return a % b; }
s64 signed_long_quotient(s64 a, s64 b) { return a / b; }
s64 signed_long_remainder(s64 a, s64 b) { return a % b; }
