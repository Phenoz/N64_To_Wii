/*
 * Runs an N64 game's own code from a dump of its memory and, at each call of
 * a function the port has in C, runs that C too (compiled for the same
 * processor) from the same state, and compares what the two did: the value
 * returned and every word of memory they left behind. shadow_check.py
 * prepares the input and explains the output.
 *
 * SHADOW_WATCH=<address> <program> <input> says what writes that word, in the
 * original's run and in the C's (from 0x9F000000 up).
 *
 * SHADOW_CALLS=<function>: the calls it makes, in both.
 *
 * Input, one per line (addresses in hex):
 *   ram <file>                      8 MB, the console's byte order
 *   rom <file>                      for the cartridge transfers the code asks for
 *   load <address> <file> <offset> <size>
 *   zero <address> <size>
 *   obj <name>                      the C functions that follow are of this file
 *   fn <original> <C's> <returns> <name> <room> [arguments [address it runs at]]
 *                                   returns: v i b B h H l f d; room: bytes of its arguments on the stack;
 *                                   arguments: as those, p<n>: a pointer to type n, ?: not known
 *   fuzz <n>                        after the frames: n made-up cases for each function
 *   hook <address> <kind> [value]   a function not run: ret, recv, send, pidma, epidma, count, time
 *   message <value>, &<value>       what a wait on an empty queue gets: it, or a pointer to it (16 bits)
 *   fr1                             the game uses all 32 float registers as 64-bit ones
 *   tlb <i> <mask> <virt> <even> <odd>   an entry of the TLB, as osMapTLB sets it
 *   poke <address> <word>           change the memory first
 *   times <n>                       compare each function at most n times
 *   loop <function> <head> <n>      a pass of the endless loop that starts at head, n times: the
 *                                   function runs up to it without calling anything, for its registers
 *   call <address> <n> [args...]    run it n times (a frame function), then compare notes
 */
#include <fenv.h>
#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xmmintrin.h>

typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
typedef int64_t s64;

#define STACK_TOP 0x9E0F0000u
#define STACK_LOW 0x9E000000u
#define C_BASE 0x9F000000u
#define RETURN 0x9DFFFFF0u

static uint8_t *page[65536]; /* 64 KB each, big-endian bytes */
static uint8_t *rom;
static long romSize;

typedef struct {
    s64 r[32], hi, lo;
    u32 f[32], fcr;
    u64 odd[32]; /* the odd float registers when they are registers of their own */
    int cc;
    u32 count;
} Cpu;
static Cpu c;

typedef struct { u32 addr, old; } Log;
static Log *wlog;
static size_t nlog, maxlog;
static u64 steps, stepLimit, total; /* total: never set back */
static jmp_buf *trap;
static char why[200];
static u32 curpc;
static u32 watch; /* SHADOW_WATCH=<address>: say what writes it */
static u32 message; /* what a wait on an empty queue gets */
static int poisoned; /* fill new stack frames with poison: what a function reads there it never set */
static u32 poison;
static int tracing;
static const char *traced; /* SHADOW_CALLS=<function>: the calls it makes, in both */
static u32 loopHead, loopSp, loopEntry; /* "loop": where a pass starts; the function it is in, while getting there */

enum { H_NONE, H_RET, H_RECV, H_SEND, H_PIDMA, H_EPIDMA, H_COUNT, H_TIME, H_MAP, H_UNMAP };
typedef struct { char *name; } Obj;
typedef struct {
    u32 orig, cc, at; /* at: the address it was called by (orig, or through the TLB) */
    char ret, *name;
    int obj, seen, differ, left, hook, args;
    u32 leftAt, leftO, leftC; /* the first of those: where, the original's value, the C's */
    u32 value;
    u64 cost; /* instructions its comparisons took */
    char *sig; /* its arguments: "p<type>" a pointer, i b B h H, f, d, l; "?" not known */
    u32 real[4][8], realF[4][4]; /* arguments of calls seen */
    int nreal, tried, ended, bad, fewest; /* fuzz: cases, those the original got through, those that differ; the least changed of these: */
    char *badText;
} Fn;
static Fn *fns;
static int nfn, times = 40;
static int fuzzing;
static char fuzzText[400];
static Fn *covering;            /* the function whose instructions are noted */
static uint8_t covered[16384];
static int newCover, coverSize;
static struct Read { u32 a; int n; } reads[2][128]; /* places the original and the C read */
static int nreads[2], reading = -1;
#define MOST_STEPS 100000000ull /* a function's comparisons end after so many instructions */
static Obj *objs;
static int nobj;
static int hash[1 << 18];

static u32 hashOf(u32 a) { return (a >> 2) * 2654435761u >> 14; }
static Fn *fnAt(u32 a) {
    u32 h = hashOf(a);
    while (hash[h]) {
        if (fns[hash[h] - 1].orig == a) return &fns[hash[h] - 1];
        h = (h + 1) & 0x3FFFF;
    }
    return NULL;
}
static Fn *addFn(u32 a) {
    Fn *f = fnAt(a);
    u32 h;
    if (f) return f;
    if (nfn % 1024 == 0) fns = realloc(fns, (nfn + 1024) * sizeof *fns);
    memset(&fns[nfn], 0, sizeof *fns);
    fns[nfn].orig = a;
    fns[nfn].obj = -1;
    h = hashOf(a);
    while (hash[h]) h = (h + 1) & 0x3FFFF;
    hash[h] = ++nfn;
    return &fns[nfn - 1];
}

static void fault(const char *what, u32 a) {
    snprintf(why, sizeof why, "%s %08x at %08x", what, a, curpc);
    longjmp(*trap, 1);
}
static struct { u32 virt, phys[2], size; } tlb[32]; /* size: of a page, 0: not used */
static int mapped;                                  /* any of them is */
static void map(int i, u32 mask, u32 virt, u32 even, u32 odd) {
    tlb[i & 31].size = ((mask >> 13) + 1) << 12;
    tlb[i & 31].virt = virt & ~(tlb[i & 31].size * 2 - 1);
    tlb[i & 31].phys[0] = even, tlb[i & 31].phys[1] = odd;
    mapped = 1;
}
/* The one address of a place in memory: 0x80000000 and up. */
static u32 plain(u32 a) {
    int i;
    if (a >> 28 == 10) return a - 0x20000000; /* uncached */
    if (mapped && a >> 31 == 0 && !page[a >> 16])
        for (i = 0; i < 32; i++) {
            u32 off = a - tlb[i].virt, half;
            if (tlb[i].size && off < tlb[i].size * 2 && (half = tlb[i].phys[off >= tlb[i].size]) != 0xFFFFFFFFu)
                return 0x80000000u + half + (off & (tlb[i].size - 1));
        }
    return a;
}
static uint8_t *at(u32 a) {
    uint8_t *p;
    a = plain(a);
    p = page[a >> 16];
    return p ? p + (a & 0xFFFF) : NULL;
}
static int isIo(u32 a) { return a >= 0xA3F00000u && a < 0xB0000000u; }
static u32 peek(u32 a) {
    uint8_t *p = at(a & ~3u);
    return p ? (u32) p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3] : 0;
}
static u32 rd(u32 a, int n) {
    uint8_t *p = at(a);
    u32 v = 0;
    int i;
    if (!p) {
        if (isIo(a) || loopEntry) return 0;
        if (a >= 0xB0000000u && a < 0xB0000000u + romSize) p = rom + (a - 0xB0000000u);
        else fault("read of", a);
    }
    if (reading >= 0 && a != curpc && (a < STACK_LOW || a >= STACK_TOP) && a >> 24 != C_BASE >> 24) {
        int k = nreads[reading];
        struct Read *r = reads[reading];
        while (k-- > 0 && r[k].a != a) ;
        if (k < 0 && nreads[reading] < 128) r[nreads[reading]].a = a, r[nreads[reading]++].n = n;
    }
    if (a & (n - 1)) {
        if (loopEntry) return 0; /* what comes before the loop has been done: doing it again goes wrong */
        fault("misaligned read of", a);
    }
    for (i = 0; i < n; i++) v = v << 8 | p[i];
    return v;
}
static void note(u32 w) {
    if (nlog == maxlog) wlog = realloc(wlog, (maxlog = maxlog ? maxlog * 2 : 1 << 20) * sizeof *wlog);
    wlog[nlog].addr = w;
    wlog[nlog++].old = peek(w);
}
static void put(u32 a, u32 v) {
    uint8_t *p = at(a);
    p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v;
}
static void wrRaw(u32 a, int n, u32 v) { /* no alignment check, within a word */
    uint8_t *p = at(a);
    int i;
    if (!p) {
        if (isIo(a) || loopEntry) return;
        fault("write to", a);
    }
    a = plain(a);
    note(a & ~3u);
    if (watch && (a & ~3u) == watch) printf("WRITE %08x by %08x (ra %08x): %08x\n", a, curpc, (u32) c.r[31], v);
    for (i = n - 1; i >= 0; i--, v >>= 8) p[i] = v;
}
static void wr(u32 a, int n, u32 v) {
    if (a & (n - 1)) {
        if (loopEntry) return;
        fault("misaligned write to", a);
    }
    wrRaw(a, n, v);
}
static void undo(size_t mark) {
    while (nlog > mark) nlog--, put(wlog[nlog].addr, wlog[nlog].old);
}

/* Two ways to use the float registers: in pairs, an odd one the upper half of
 * the even one before it (the C's way, and most games'), or, with "fr1", 32 of
 * 64 bits. The even ones are the same place in both. */
static int fr1;
#define WIDE(r) (fr1 && (r) & 1 && curpc >> 24 != C_BASE >> 24)
static u32 *fr(int r) { return WIDE(r) ? (u32 *) &c.odd[r] : &c.f[r]; }
static float fs(int r) { float x; u32 w = *fr(r); if (!(w & 0x7F800000)) w &= 0x80000000u; /* the N64 stops at those */ memcpy(&x, &w, 4); return x; }
static void sets(int r, float x) {
    if (x != x) *fr(r) = 0x7FBFFFFF;
    else memcpy(fr(r), &x, 4);
}
static u64 dbits(int r) { return WIDE(r) ? c.odd[r] : (u64) c.f[r | 1] << 32 | c.f[r & ~1]; }
static void setbits(int r, u64 v) {
    if (WIDE(r)) c.odd[r] = v;
    else c.f[r | 1] = v >> 32, c.f[r & ~1] = v;
}
static double fd(int r) { u64 v = dbits(r); double x; memcpy(&x, &v, 8); return x; }
static void setd(int r, double x) {
    u64 v;
    memcpy(&v, &x, 8);
    if (x != x) v = 0x7FF7FFFFFFFFFFFFull;
    setbits(r, v);
}
static double roundMode(double x, int mode) {
    switch (mode) { case 0: return nearbyint(x); case 1: return trunc(x); case 2: return ceil(x); default: return floor(x); }
}
static u32 toWord(double x) { return x != x || x >= 2147483648.0 || x < -2147483648.0 ? 0x7FFFFFFF : (u32) (s32) x; }

static void check(Fn *f);
static void doHook(Fn *f);

/* From pc until it returns to stop with the stack as it was. shadow: compare the functions called on the way. */
static void run(u32 pc, u32 stop, u32 sp, int shadow, int entered) {
    u32 npc = pc + 4;
    int jumped = !entered, linked = 0, first = 1;
    for (;;) {
        u32 w, t, rs, rt, rd_, sa, a;
        s64 A, B, v;
        s32 im;
        int i;
        if (jumped == 1) {
            Fn *f;
            if (pc == stop && (u32) c.r[29] == sp) return;
            if (loopEntry && linked) { /* on the way to the loop: call nothing */
                pc = c.r[31], npc = pc + 4;
                c.r[2] = 0;
                linked = 0;
                continue;
            }
            f = fnAt(plain(pc));
            if (tracing) printf("CALL %08x from %08x: %08x %08x %08x %08x | v0 %08x\n", pc, (u32) c.r[31] - 8, (u32) c.r[4], (u32) c.r[5], (u32) c.r[6], (u32) c.r[7], (u32) c.r[2]);
            if (f && f->sig && !fuzzing && f->nreal < 4) {
                int k = f->nreal++;
                for (i = 0; i < 4; i++) f->real[k][i] = c.r[4 + i], f->realF[k][i] = c.f[12 + i];
                for (; i < 8; i++) f->real[k][i] = peek(c.r[29] + 4 * i);
            }
            if (f && (f->hook || (shadow && !fuzzing && f->cc && f->seen < times && f->cost < MOST_STEPS))) {
                u32 ra = c.r[31];
                if (f->hook) doHook(f);
                else f->at = pc, check(f);
                pc = ra, npc = pc + 4;
                continue;
            }
            jumped = 0;
        }
        if (pc == loopHead && (loopEntry || (!first && (u32) c.r[29] == loopSp))) return;
        first = 0;
        total++;
        if (++steps > stepLimit) curpc = pc, fault("does not end near", pc);
        curpc = pc;
        if (covering) {
            u32 k = (plain(pc) - covering->orig) >> 2;
            if (k < (u32) coverSize && !covered[k]) covered[k] = 1, newCover++;
        }
        w = rd(pc, 4);
        t = npc + 4;
        rs = w >> 21 & 31, rt = w >> 16 & 31, rd_ = w >> 11 & 31, sa = w >> 6 & 31;
        im = (int16_t) w;
        A = c.r[rs], B = c.r[rt];
        a = (u32) A + im;
        v = 0;
#define SETRT(x) do { v = (x); if (rt) c.r[rt] = v; } while (0)
#define SETRD(x) do { v = (x); if (rd_) c.r[rd_] = v; } while (0)
#define W(x) ((s64) (s32) (u32) (x))
        switch (w >> 26) {
        case 0:
            switch (w & 63) {
            case 0: SETRD(W((u32) B << sa)); break;
            case 2: SETRD(W((u32) B >> sa)); break;
            case 3: SETRD(W((s32) B >> sa)); break;
            case 4: SETRD(W((u32) B << (A & 31))); break;
            case 6: SETRD(W((u32) B >> (A & 31))); break;
            case 7: SETRD(W((s32) B >> (A & 31))); break;
            case 8: t = A; jumped = 2, linked = 0; break;
            case 9: t = A; if (rd_) c.r[rd_] = W(npc + 4); jumped = 2, linked = 1; break;
            case 12: fault("syscall", w); break;
            case 13: fault("break", w); break;
            case 15: break;
            case 16: SETRD(c.hi); break;
            case 17: c.hi = A; break;
            case 18: SETRD(c.lo); break;
            case 19: c.lo = A; break;
            case 20: SETRD((s64) ((u64) B << (A & 63))); break;
            case 22: SETRD((s64) ((u64) B >> (A & 63))); break;
            case 23: SETRD(B >> (A & 63)); break;
            case 24: v = (s64) (s32) A * (s32) B; c.lo = W(v), c.hi = W(v >> 32); break;
            case 25: v = (s64) ((u64) (u32) A * (u32) B); c.lo = W(v), c.hi = W((u64) v >> 32); break;
            case 26:
                if ((s32) B && !((s32) A == INT32_MIN && (s32) B == -1)) c.lo = W((s32) A / (s32) B), c.hi = W((s32) A % (s32) B);
                else c.lo = (s32) B ? A : (s32) A < 0 ? 1 : -1, c.hi = (s32) B ? 0 : A;
                break;
            case 27: if ((u32) B) c.lo = W((u32) A / (u32) B), c.hi = W((u32) A % (u32) B); else c.lo = -1, c.hi = A; break;
            case 28: { __int128 p = (__int128) A * B; c.lo = p, c.hi = p >> 64; break; }
            case 29: { unsigned __int128 p = (unsigned __int128) (u64) A * (u64) B; c.lo = p, c.hi = p >> 64; break; }
            case 30: if (B && !(A == INT64_MIN && B == -1)) c.lo = A / B, c.hi = A % B; break;
            case 31: if (B) c.lo = (u64) A / (u64) B, c.hi = (u64) A % (u64) B; break;
            case 32: case 33: SETRD(W((u32) A + (u32) B)); break;
            case 34: case 35: SETRD(W((u32) A - (u32) B)); break;
            case 36: SETRD(A & B); break;
            case 37: SETRD(A | B); break;
            case 38: SETRD(A ^ B); break;
            case 39: SETRD(~(A | B)); break;
            case 42: SETRD(A < B); break;
            case 43: SETRD((u64) A < (u64) B); break;
            case 44: case 45: SETRD((s64) ((u64) A + (u64) B)); break;
            case 46: case 47: SETRD((s64) ((u64) A - (u64) B)); break;
            case 52: if (A == B) fault("trap", w); break;
            case 56: SETRD((s64) ((u64) B << sa)); break;
            case 58: SETRD((s64) ((u64) B >> sa)); break;
            case 59: SETRD(B >> sa); break;
            case 60: SETRD((s64) ((u64) B << (sa + 32))); break;
            case 62: SETRD((s64) ((u64) B >> (sa + 32))); break;
            case 63: SETRD(B >> (sa + 32)); break;
            default: fault("instruction", w);
            }
            break;
        case 1: {
            int yes = rt & 1 ? A >= 0 : A < 0;
            if (rt & 16) c.r[31] = W(npc + 4);
            if (yes) { t = npc + (im << 2); if (rt & 16) jumped = 2, linked = 1; }
            else if (rt & 2) { pc = npc + 4, npc = pc + 4; continue; }
            break;
        }
        case 2: t = (npc & 0xF0000000u) | (w & 0x3FFFFFF) << 2; jumped = 2, linked = 0; break;
        case 3: c.r[31] = W(npc + 4); t = (npc & 0xF0000000u) | (w & 0x3FFFFFF) << 2; jumped = 2, linked = 1; break;
        case 4: case 5: case 6: case 7: case 20: case 21: case 22: case 23: {
            int k = w >> 26 & 3, yes = k == 0 ? A == B : k == 1 ? A != B : k == 2 ? A <= 0 : A > 0;
            if (yes) t = npc + (im << 2);
            else if (w >> 30) { pc = npc + 4, npc = pc + 4; continue; }
            break;
        }
        case 8: case 9:
            SETRT(W((u32) A + im));
            if (poisoned && rs == 29 && rt == 29 && im < 0) {
                u32 p;
                for (p = a; p < (u32) A; p += 4) put(p, poison);
            }
            break;
        case 10: SETRT(A < im); break;
        case 11: SETRT((u64) A < (u64) (s64) im); break;
        case 12: SETRT(A & (w & 0xFFFF)); break;
        case 13: SETRT(A | (w & 0xFFFF)); break;
        case 14: SETRT(A ^ (w & 0xFFFF)); break;
        case 15: SETRT(W(w << 16)); break;
        case 16:
            if (rs == 0 && rt) c.r[rt] = rd_ == 9 ? W(c.count += 50) : 0; /* mfc0: Count, else 0 */
            else if (rs & 16 && (w & 63) == 24) fault("eret", w);
            break;
        case 17:
            switch (rs) {
            case 0: SETRT(W(*fr(rd_))); break;
            case 1: SETRT((s64) dbits(rd_)); break;
            case 2: SETRT(rd_ == 31 ? W((c.fcr & ~(1u << 23)) | (u32) c.cc << 23) : 0); break;
            case 4: *fr(rd_) = B; break;
            case 5: setbits(rd_, B); break;
            case 6: if (rd_ == 31) c.fcr = B, c.cc = B >> 23 & 1; break;
            case 8:
                if (c.cc == (int) (rt & 1)) t = npc + (im << 2);
                else if (rt & 2) { pc = npc + 4, npc = pc + 4; continue; }
                break;
            case 16: case 17: {
                int dbl = rs == 17, fn = w & 63, D = sa, S = rd_, T = rt;
                double x = dbl ? fd(S) : fs(S), y = 0;
                if (fn < 4 || fn >= 48) y = dbl ? fd(T) : fs(T);
                switch (fn) {
                case 0: if (dbl) setd(D, x + y); else sets(D, (float) x + (float) y); break;
                case 1: if (dbl) setd(D, x - y); else sets(D, (float) x - (float) y); break;
                case 2: if (dbl) setd(D, x * y); else sets(D, (float) x * (float) y); break;
                case 3: if (dbl) setd(D, x / y); else sets(D, (float) x / (float) y); break;
                case 4: if (dbl) setd(D, sqrt(x)); else sets(D, sqrtf((float) x)); break;
                case 5: if (dbl) setd(D, fabs(x)); else *fr(D) = *fr(S) & 0x7FFFFFFF; break;
                case 6: if (dbl) setbits(D, dbits(S)); else *fr(D) = *fr(S); break;
                case 7: if (dbl) setbits(D, dbits(S) ^ 1ull << 63); else *fr(D) = *fr(S) ^ 0x80000000u; break;
                case 8: case 9: case 10: case 11: case 37:
                    setbits(D, (u64) (s64) roundMode(x, fn == 37 ? (int) (c.fcr & 3) : (int) (fn & 3))); break;
                case 12: case 13: case 14: case 15: case 36:
                    *fr(D) = toWord(roundMode(x, fn == 36 ? (int) (c.fcr & 3) : (int) (fn & 3))); break;
                case 32: sets(D, (float) x); break;
                case 33: setd(D, x); break;
                default:
                    if (fn < 48) fault("instruction", w);
                    c.cc = (x != x || y != y) ? fn & 1 : (fn & 2 && x == y) || (fn & 4 && x < y);
                }
                break;
            }
            case 20: if ((w & 63) == 32) sets(sa, (float) (s32) *fr(rd_)); else setd(sa, (s32) *fr(rd_)); break;
            case 21: if ((w & 63) == 32) sets(sa, (float) (s64) dbits(rd_)); else setd(sa, (double) (s64) dbits(rd_)); break;
            default: fault("instruction", w);
            }
            break;
        case 24: case 25: SETRT((s64) ((u64) A + im)); break;
        case 26: { int k = a & 7, i; u64 x = c.r[rt]; for (i = 0; i < 8 - k; i++) { int s = 56 - 8 * i; x = (x & ~(255ull << s)) | (u64) rd(a + i, 1) << s; } SETRT((s64) x); break; }
        case 27: { int k = a & 7, i; u64 x = c.r[rt]; for (i = 0; i <= k; i++) { int s = 8 * i; x = (x & ~(255ull << s)) | (u64) rd(a - i, 1) << s; } SETRT((s64) x); break; }
        case 32: SETRT((int8_t) rd(a, 1)); break;
        case 33: SETRT((int16_t) rd(a, 2)); break;
        case 34: { int k = a & 3; u32 x = peek(a) << 8 * k; if (!at(a)) fault("read of", a); SETRT(W(k ? x | ((u32) B & ((1u << 8 * k) - 1)) : x)); break; }
        case 35: SETRT(W(rd(a, 4))); break;
        case 36: SETRT(rd(a, 1)); break;
        case 37: SETRT(rd(a, 2)); break;
        case 38: { int k = 3 - (a & 3); u32 x = peek(a) >> 8 * k; if (!at(a)) fault("read of", a); SETRT(W(k ? x | ((u32) B & ~(0xFFFFFFFFu >> 8 * k)) : x)); break; }
        case 39: SETRT((s64) (u64) rd(a, 4)); break;
        case 40: wr(a, 1, B); break;
        case 41: wr(a, 2, B); break;
        case 42: { int k = a & 3; wrRaw(a, 4 - k, (u32) B >> 8 * k); break; }
        case 43: wr(a, 4, B); break;
        case 44: { int k = a & 7, i; for (i = 0; i < 8 - k; i++) wr(a + i, 1, (u64) B >> (56 - 8 * i)); break; }
        case 45: { int k = a & 7, i; for (i = 0; i <= k; i++) wr(a - i, 1, (u64) B >> 8 * i); break; }
        case 46: { int k = a & 3; wrRaw(a & ~3u, k + 1, B); break; }
        case 47: break; /* cache */
        case 48: SETRT(W(rd(a, 4))); break;
        case 49: *fr(rt) = rd(a, 4); break;
        case 53: { u32 h = rd(a, 4); setbits(rt, (u64) h << 32 | rd(a + 4, 4)); break; }
        case 55: { u64 h = rd(a, 4); SETRT((s64) (h << 32 | rd(a + 4, 4))); break; }
        case 56: wr(a, 4, B); if (rt) c.r[rt] = 1; break;
        case 57: wr(a, 4, *fr(rt)); break;
        case 61: { u64 x = dbits(rt); wr(a, 4, x >> 32); wr(a + 4, 4, x); break; }
        case 63: wr(a, 4, (u64) B >> 32); wr(a + 4, 4, B); break;
        default: fault("instruction", w);
        }
        pc = npc, npc = t;
        /* jumped 2: the delay slot is next, then the target */
        if (jumped == 2) jumped = 3;
        else if (jumped == 3) jumped = 1;
    }
}

/* ------------------------------------------------------------------ libultra */
static void copyIn(u32 dram, u32 cart, u32 n) {
    u32 i;
    cart &= 0x0FFFFFFF;
    if (fuzzing && n > 0x10000) fault("a long copy to", dram);
    steps += n, total += n; /* not for nothing */
    for (i = 0; i < n; i++) {
        if (cart + i >= (u32) romSize || !at(dram + i)) continue;
        if (((dram + i) & 3) == 0 && i + 4 <= n && cart + i + 4 <= (u32) romSize) {
            const uint8_t *p = rom + cart + i;
            wrRaw(dram + i, 4, (u32) p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]);
            i += 3;
        } else wrRaw(dram + i, 1, rom[cart + i]);
    }
}
static int push(u32 q, u32 msg) { /* OSMesgQueue: mtqueue, fullqueue, validCount, first, msgCount, msg */
    u32 n, first, max;
    if (!at(q)) return 0;
    n = rd(q + 8, 4), first = rd(q + 12, 4), max = rd(q + 16, 4);
    if (!max || n >= max) return 0;
    wr(rd(q + 20, 4) + (first + n) % max * 4, 4, msg);
    wr(q + 8, 4, n + 1);
    return 1;
}
static void doHook(Fn *f) {
    u32 a0 = c.r[4], a1 = c.r[5], a2 = c.r[6], a3 = c.r[7], sp = c.r[29];
    s64 v = 0;
    switch (f->hook) {
    case H_RET: v = (s32) f->value; break;
    case H_MAP: map(a0, a1, a2, a3, rd(sp + 16, 4)); break; /* osMapTLB(index, mask, virt, even, odd, asid) */
    case H_UNMAP: memset(tlb, 0, sizeof tlb); break;
    case H_COUNT: v = (s32) (c.count += 50); break;
    case H_TIME: c.count += 50; c.r[3] = (s32) c.count; v = 0; break;
    case H_RECV: {
        u32 n = rd(a0 + 8, 4), first = rd(a0 + 12, 4), max = rd(a0 + 16, 4);
        if (n && !max) fault("no queue", a0);
        if (n) {
            if (a1) wr(a1, 4, rd(rd(a0 + 20, 4) + first * 4, 4));
            wr(a0 + 12, 4, (first + 1) % max);
            wr(a0 + 8, 4, n - 1);
        } else if (a2 == 0) v = -1;
        else if (a1) wr(a1, 4, message); /* what it waits for has happened */
        break;
    }
    case H_SEND: v = push(a0, a1) || a2 ? 0 : -1; break;
    case H_PIDMA: /* osPiStartDma(mb, pri, dir, cart, dram, size, queue) */
        if (a2 == 0) copyIn(rd(sp + 16, 4), a3, rd(sp + 20, 4));
        push(rd(sp + 24, 4), a0);
        break;
    case H_EPIDMA: /* osEPiStartDma(handle, mb, dir): mb: hdr (type, pri, status, queue), dram, cart, size */
        if (a2 == 0) copyIn(rd(a1 + 8, 4), rd(a1 + 12, 4), rd(a1 + 16, 4));
        push(rd(a1 + 4, 4), a1);
        break;
    }
    c.r[2] = v;
}

/* ------------------------------------------------------------------ comparing */
typedef struct { u32 addr, val; } Pair;
static int cmpPair(const void *x, const void *y) {
    u32 a = ((const Pair *) x)->addr, b = ((const Pair *) y)->addr;
    return a < b ? -1 : a > b;
}
static Pair *written(size_t mark, int *n) { /* what was written since, with its values now */
    Pair *p = malloc((nlog - mark + 1) * sizeof *p);
    size_t i;
    int k = 0, m = 0;
    for (i = mark; i < nlog; i++) p[m].addr = wlog[i].addr, p[m++].val = 0;
    qsort(p, m, sizeof *p, cmpPair);
    for (i = 0; i < (size_t) m; i++)
        if (!k || p[k - 1].addr != p[i].addr) p[k++] = p[i];
    for (i = 0; i < (size_t) k; i++) p[i].val = peek(p[i].addr);
    *n = k;
    return p;
}
static int find(const Pair *p, int n, u32 a, u32 *v) {
    int lo = 0, hi = n;
    while (lo < hi) {
        int m = (lo + hi) / 2;
        if (p[m].addr < a) lo = m + 1;
        else hi = m;
    }
    if (lo < n && p[lo].addr == a) { *v = p[lo].val; return 1; }
    return 0;
}
static int isNan(u32 v) { return (v & 0x7F800000) == 0x7F800000 && v & 0x7FFFFF; }
/* The same value? The C's own constants, functions and stack frames lie elsewhere. */
static int alike(u32 o, u32 v) {
    u32 a = v;
    int i, k;
    if (o == v || (isNan(o) && isNan(v)) || (fuzzing && (o << 1 | v << 1) == 0)) return 1; /* with made-up numbers: -0 and 0 */
    if (o >= STACK_LOW && o < STACK_TOP && v >= STACK_LOW && v < STACK_TOP) return 1;
    if (v >> 24 == 0x1F || v >> 24 == 0xBF) a = v | 0x80000000u, a &= ~0x20000000u, o = (o & 0x1FFFFFFF) | 0x80000000u;
    if (a >> 24 != 0x9F) return 0;
    for (i = 0; i < nfn; i++) if (fns[i].cc == a) return fns[i].orig == o;
    if (!at(o) || !at(a)) return 0;
    for (k = 0; k < 8; k++) {
        if (at(o)[k] != at(a)[k]) return 0;
        if (at(o)[k] == 0 && k) break; /* a short string */
    }
    return 1;
}

/* The words of a function's arguments: kind and type of each (o32's places). */
static int places(const char *s, char kind[8], int type[8]) {
    int k = 0;
    memset(kind, 0, 8);
    for (; *s && k < 8; s += strcspn(s, ","), s += *s == ',') {
        type[k] = *s == 'p' ? atoi(s + 1) : 0;
        if (*s == 'd' || *s == 'l') {
            k += k & 1;
            if (k > 6) return 0;
            kind[k++] = *s, kind[k] = '-', type[k++] = 0;
        } else kind[k++] = *s;
    }
    return k;
}
/* Fill what is no argument of the function's: the argument registers it does not have. */
static void spare(const Fn *f, u32 with) {
    char kind[8];
    int type[8], i, n, fp = 0;
    if (!f->sig || *f->sig == '?') return;
    n = places(f->sig, kind, type);
    for (i = n; i < 4; i++) c.r[4 + i] = (s32) with;
    for (i = 0; i < n && i < 4 && fp < 2 && (kind[i] == 'f' || kind[i] == 'd'); i += kind[i] == 'd' ? 2 : 1) fp++;
    if (fp < 1) c.f[12] = c.f[13] = with;
    if (fp < 2) c.f[14] = c.f[15] = with;
}

/* Which bits of what the original leaves come from whatever was in the stack
 * and the scratch registers before: run it again over two other leftovers.
 * g holds, for each word of A, the bits that changed. */
static u32 *leftovers(const Fn *f, const Cpu *before, const Pair *A, int na, u32 r[2]) {
    static const u32 fill[2] = {0, 0x55AA5533};
    u32 *g = calloc(na + 1, 4), a, sp = before->r[29], ra = before->r[31];
    Cpu first = c;
    int k, i, n;
    r[0] = r[1] = 0;
    for (k = 0; k < 2; k++) {
        size_t mark = nlog;
        jmp_buf here, *outer = trap;
        u64 start = steps, limit = stepLimit;
        c = *before;
        for (a = sp - 0x4000; a < sp; a += 4) put(a, fill[k]);
        for (i = 1; i < 26; i++)
            if (i < 4 || (i > 7 && i < 26) || i == 30) c.r[i] = (s32) fill[k];
        for (i = 0; i < 20; i++)
            if (i < 12 || i > 15) c.f[i] = fill[k];
        spare(f, fill[k]);
        trap = &here;
        stepLimit = steps + (fuzzing ? 400000 : 50000000);
        poisoned = 1, poison = fill[k];
        if (setjmp(here) == 0) {
            Pair *B;
            run(f->at, ra, sp, 0, 1);
            B = written(mark, &n);
            for (i = 0; i < na; i++) {
                u32 v = peek(A[i].addr);
                u32 d = v ^ A[i].val;
                int b;
                for (b = 0; b < 32; b += 8)
                    if (d >> b & 255) g[i] |= 255u << b;
            }
            free(B);
            for (i = 0; i < 2; i++)
                r[i] |= f->ret == 'f' ? c.f[0] ^ first.f[0] : f->ret == 'd' ? c.f[1 - i] ^ first.f[1 - i]
                                                            : (u32) c.r[2 + i] ^ (u32) first.r[2 + i];
        }
        trap = outer;
        poisoned = 0;
        steps = start, stepLimit = limit;
        undo(mark);
    }
    c = first;
    return g;
}

/* One run over a stack filled with a pattern, new frames too: what it wrote. */
static Pair *patterned(const Fn *f, u32 code, const Cpu *before, u64 most, int *n, Cpu *after) {
    u32 a, sp = before->r[29], ra = before->r[31];
    size_t mark = nlog;
    jmp_buf here, *outer = trap;
    u64 start = steps, limit = stepLimit;
    Pair *volatile p = NULL;
    (void) f;
    c = *before;
    for (a = sp - 0x4000; a < sp; a += 4) put(a, 0x55AA5533);
    trap = &here;
    stepLimit = steps + most;
    poisoned = 1, poison = 0x55AA5533;
    if (setjmp(here) == 0) {
        run(code, ra, sp, 0, 1);
        p = written(mark, n);
    }
    trap = outer;
    poisoned = 0;
    steps = start, stepLimit = limit;
    undo(mark);
    *after = c;
    return p;
}

/* Do the two agree when both run over the same leftovers? Then a difference
 * came from what the C left on the stack for a function it calls, which reads
 * something there that it never set. g, gr as from leftovers(). */
static int agree(const Fn *f, const Cpu *before, u64 most, const Pair *U, int nu, const u32 *g, const u32 gr[2]) {
    Cpu was = c, x, y;
    int na = 0, nb = 0, i, ok;
    u32 sp = before->r[29];
    Pair *A = patterned(f, f->at, before, most, &na, &x), *B = patterned(f, f->cc, before, most, &nb, &y);
    ok = A && B;
    for (i = 0; ok && i < na + nb; i++) {
        u32 a = i < na ? A[i].addr : B[i - na].addr, o, v;
        const Pair *q = bsearch(&(Pair){a, 0}, U, nu, sizeof *U, cmpPair);
        if (a >= C_BASE && a < 0xA0000000u) continue;
        if (a >= STACK_LOW && a < sp + 16 + f->args) continue;
        if (!find(A, na, a, &o)) o = peek(a);
        if (!find(B, nb, a, &v)) v = peek(a);
        ok = alike(o, v) || (q && ((o ^ v) & ~g[q - U]) == 0);
    }
    if (ok && f->ret == 'f') ok = alike(x.f[0], y.f[0]) || gr[0];
    else if (ok && f->ret == 'd') ok = x.f[0] == y.f[0] && x.f[1] == y.f[1];
    else if (ok && f->ret == 'i') ok = alike(x.r[2], y.r[2]) || gr[0];
    else if (ok && f->ret != 'v') ok = f->ret == 'l' ? x.r[2] == y.r[2] && x.r[3] == y.r[3] : f->ret == 'b' || f->ret == 'B' ? !((x.r[2] ^ y.r[2]) & 255) : !((x.r[2] ^ y.r[2]) & 0xFFFF);
    free(A);
    free(B);
    c = was;
    return ok;
}

static void report(Fn *f, const char *what, u32 o, u32 v, const Cpu *in) {
    if (fuzzing) snprintf(fuzzText, sizeof fuzzText, "%s original %08x C %08x", what, o, v);
    else if (f->differ == 1)
        printf("DIFF %s %s | %s original %08x C %08x | a0 %08x a1 %08x a2 %08x a3 %08x f12 %08x f14 %08x call %d\n", f->name,
               objs[f->obj].name, what, o, v, (u32) in->r[4], (u32) in->r[5], (u32) in->r[6], (u32) in->r[7], in->f[12],
               in->f[14], f->seen);
}

static void check(Fn *f) {
    Cpu before = c, after, cafter;
    size_t mark = nlog;
    u32 ra = c.r[31], sp = c.r[29];
    int na, nb, i, bad = 0, faulted = 0;
    u64 start = steps, limit = stepLimit, len;
    Pair *A, *B, *U = NULL; /* what the original wrote, what the C did, both (with the original's values) */
    int nu = 0;
    u32 *g = NULL, gr[2] = {0, 0};
    jmp_buf here, *outer = trap;
    Obj *ob = &objs[f->obj];
    int id = f - fns;

    f->seen++;
    if (traced && !strcmp(traced, f->name)) {
        size_t m = nlog;
        tracing = 1;
        printf("ORIGINAL %s call %d\n", f->name, f->seen);
        run(f->at, ra, sp, 0, 1);
        undo(m);
        c = before;
        tracing = 0;
    }
    run(f->at, ra, sp, 1, 1);
    f = &fns[id];
    len = steps - start;
    after = c;
    A = written(mark, &na);
    undo(mark);

    c = before;
    trap = &here;
    stepLimit = steps + len * 20 + 100000;
    if (traced && !strcmp(traced, f->name)) tracing = 1, printf("C %s\n", f->name);
    if (fuzzing) reading = 1, nreads[1] = 0;
    if (setjmp(here) == 0) run(f->cc, ra, sp, 0, 1);
    else faulted = 1;
    reading = -1;
    tracing = 0;
    f = &fns[id];
    trap = outer;
    f->cost += steps - start;
    steps = start + len;
    stepLimit = limit;
    cafter = c;
    if (faulted) {
        f->differ++;
        if (fuzzing) snprintf(fuzzText, sizeof fuzzText, "the C stops: %s", why);
        else if (f->differ == 1)
            printf("STOP %s %s | the C stops: %s | a0 %08x a1 %08x a2 %08x a3 %08x f12 %08x call %d\n", f->name, ob->name, why,
                   (u32) before.r[4], (u32) before.r[5], (u32) before.r[6], (u32) before.r[7], before.f[12], f->seen);
        undo(mark);
    } else {
        char what[120];
        B = written(mark, &nb);
        undo(mark);
        U = malloc((na + nb + 1) * sizeof *U);
        for (i = 0; i < na + nb; i++) {
            u32 a = i < na ? A[i].addr : B[i - na].addr, o;
            if (i < na) U[nu++] = A[i];
            else if (!find(A, na, a, &o)) U[nu].addr = a, U[nu++].val = peek(a);
        }
        qsort(U, nu, sizeof *U, cmpPair);
        for (i = 0; i < na + nb && !bad; i++) {
            u32 a = i < na ? A[i].addr : B[i - na].addr, o, x;
            if (a >= C_BASE && a < 0xA0000000u) continue;
            if (a >= STACK_LOW && a < sp + 16 + f->args) continue;
            if (!find(A, na, a, &o)) o = peek(a);
            if (!find(B, nb, a, &x)) x = peek(a);
            if (!alike(o, x)) {
                if (!g) {
                    g = leftovers(f, &before, U, nu, gr);
                    f = &fns[id];
                    f->cost += 2 * len;
                }
                {
                    Pair *q = bsearch(&(Pair){a, 0}, U, nu, sizeof *U, cmpPair);
                    if (q && ((o ^ x) & ~g[q - U]) == 0) {
                        if (!f->left++) f->leftAt = a, f->leftO = o, f->leftC = x;
                        continue;
                    }
                }
                bad = 1;
                if (agree(f, &before, len * 20 + 100000, U, nu, g, gr)) {
                    if (!f->left++) f->leftAt = a, f->leftO = o, f->leftC = x;
                    continue;
                }
                f->differ++;
                snprintf(what, sizeof what, "memory %08x", a);
                report(f, what, o, x, &before);
            }
        }
        for (i = 16; i < 31 && !bad; i++) { /* what a function has to give back as it was */
            if ((i > 23 && i < 28) || (u32) cafter.r[i] == (u32) before.r[i]) continue;
            bad = 1;
            f->differ++;
            snprintf(what, sizeof what, "register %d not given back (the C writes past a variable of its own?):", i);
            report(f, what, (u32) before.r[i], (u32) cafter.r[i], &before);
        }
        if (!bad) {
            u32 o = after.r[2], x = cafter.r[2], o2 = 0, x2 = 0;
            switch (f->ret) {
            case 'v': o = x = 0; break;
            case 'b': o = (int8_t) o, x = (int8_t) x; break;
            case 'B': o &= 255, x &= 255; break;
            case 'h': o = (int16_t) o, x = (int16_t) x; break;
            case 'H': o &= 0xFFFF, x &= 0xFFFF; break;
            case 'l': o2 = after.r[3], x2 = cafter.r[3]; break;
            case 'f': o = after.f[0], x = cafter.f[0]; break;
            case 'd': o = after.f[1], x = cafter.f[1], o2 = after.f[0], x2 = cafter.f[0]; break;
            }
            if (!alike(o, x) || o2 != x2) {
                if (!g) g = leftovers(f, &before, U, nu, gr), f = &fns[id];
                if (gr[0] && (o2 == x2 || gr[1])) {
                    if (!f->left++) f->leftAt = 0, f->leftO = o, f->leftC = x;
                }
                else f->differ++,
                report(f, "returned", o, x, &before);
            }
        }
        free(B);
        free(U);
        free(g);
    }
    for (i = 0; i < na; i++) note(A[i].addr), put(A[i].addr, A[i].val);
    free(A);
    c = after;
}

/* fuzz: functions the frames did not reach, or not all of. Each is called with
 * arguments of real calls, or made-up ones that fit its types, over memory in
 * which a few of the words it reads are changed; cases that take it somewhere
 * new are changed further. Whatever the arguments, the C has to do what the
 * original does, wherever that gets through. */
typedef struct {
    u32 w[8], f[4];
    struct { u32 a, v; int n; } poke[6];
    int np, nread;
    struct Read read[64];
} Case;
static struct Pool { u32 v[64]; int n; } *pools; /* pointers seen, by type; 0: of any */
static int npools;
static u32 seed;
static u32 rnd(u32 n) {
    seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
    return n ? seed % n : 0;
}
static int isRam(u32 a) { return a >= 0x80000400u && a < 0x80800000u; }
static void toPool(int t, u32 v) {
    struct Pool *p;
    int i;
    if (t >= npools) {
        pools = realloc(pools, (t + 64) * sizeof *pools);
        memset(pools + npools, 0, (t + 64 - npools) * sizeof *pools);
        npools = t + 64;
    }
    p = &pools[t];
    for (i = 0; i < p->n && i < 64; i++) if (p->v[i] == v) return;
    p->v[p->n++ % 64] = v;
}
static u32 someInt(void) {
    static const u32 v[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 15, 16, 20, 31, 32, 50, 64, 100, 127, 0xFFFFFFFF, 0xFFFFFFFE, 0xFFFFFFF0};
    return rnd(3) ? v[rnd(8)] : v[rnd(sizeof v / sizeof *v)];
}
static u32 someFloat(void) {
    static const float v[] = {0, 1, -1, 0.5f, 2, 10, -10, 100, 0.1f, 3.14159f, 45, 90, 1000, -0.25f, 255, 1.5f};
    u32 x;
    memcpy(&x, &v[rnd(16)], 4);
    return x;
}
static u32 somePointer(int t) {
    struct Pool *p = t < npools && pools[t].n ? &pools[t] : &pools[0];
    if (rnd(24) == 0) return 0;
    if (p == &pools[t] && rnd(8) == 0) p = &pools[0];
    return p->n ? p->v[rnd(p->n < 64 ? p->n : 64)] : 0;
}
static void makeArgs(Case *k, const Fn *f) {
    char kind[8];
    int type[8], i, n = places(f->sig, kind, type), fp = 0;
    for (i = 0; i < 8; i++) k->w[i] = someInt();
    for (i = 0; i < 4; i++) k->f[i] = someFloat();
    if (*f->sig == '?') {
        for (i = 0; i < 4; i++) k->w[i] = rnd(2) ? somePointer(0) : someInt();
        return;
    }
    for (i = 0; i < n; i++) {
        u32 v = someInt();
        switch (kind[i]) {
        case 'p': v = somePointer(type[i]); break;
        case 'f': v = someFloat(); break;
        case 'b': v = (int8_t) v; break;
        case 'B': v = (uint8_t) v; break;
        case 'h': v = (int16_t) v; break;
        case 'H': v = (uint16_t) v; break;
        case 'd': { double x; float y; u32 b = someFloat(); u64 u; memcpy(&y, &b, 4), x = y, memcpy(&u, &x, 8); v = u >> 32, k->w[i + 1] = u; break; }
        case 'l': v = 0; break;
        case '-': continue;
        }
        k->w[i] = v;
        if (fp == i && i < 4 && kind[i] == 'f') k->f[i ? 2 : 0] = v, fp = i ? 9 : 1;
        else if (fp == i / 2 && i < 4 && kind[i] == 'd') k->f[i ? 3 : 1] = v, k->f[i ? 2 : 0] = k->w[i + 1], fp = i ? 9 : 1;
        else fp = 9;
    }
}
static void change(Case *k, const Fn *f) {
    int i, n = 1 + rnd(2);
    if (rnd(6) == 0) {
        Case x = *k;
        makeArgs(&x, f);
        i = rnd(4);
        k->w[i] = x.w[i];
        if (rnd(2)) memcpy(k->f, x.f, sizeof k->f);
    }
    while (n-- > 0 && k->nread) {
        struct Read r = k->read[rnd(k->nread)];
        u32 v = peek(r.a) >> (r.n == 4 ? 0 : 8 * (4 - r.n - (r.a & 3))), e = v >> 23 & 255;
        if (r.n < 4) v &= (1u << 8 * r.n) - 1;
        for (i = 0; i < k->np; i++) if (k->poke[i].a == r.a) break;
        if (i == 6) i = rnd(6);
        if (r.n == 4 && (isRam(v) || v >> 24 == 0)) {
            if (isRam(v)) v = rnd(5) ? v : 0;
            else v = rnd(8) ? someInt() : v ? v + 1 : somePointer(0);
        } else if (r.n == 4 && e > 90 && e < 160) {
            float x;
            memcpy(&x, &v, 4);
            x = rnd(3) == 0 ? -x : rnd(2) ? x * 2 : x * 0.25f;
            memcpy(&v, &x, 4);
            if (rnd(3) == 0) v = someFloat();
        } else v = rnd(4) == 0 ? v ^ 1u << rnd(8 * r.n) : rnd(4) == 0 ? v + 1 : someInt();
        k->poke[i].a = r.a, k->poke[i].n = r.n, k->poke[i].v = v;
        if (i == k->np) k->np++;
    }
}
static int byAddress(const void *a, const void *b) { u32 x = fns[*(const int *) a].orig, y = fns[*(const int *) b].orig; return x < y ? -1 : x > y; }
static void fuzz(int cases) {
    static Case good[48];
    int *order = malloc((nfn + 1) * sizeof *order), n = 0, i, j, t;
    long size = 0, reached = 0;
    if (!npools) toPool(0, 0x80000400u);
    for (i = 0; i < nfn; i++) {
        Fn *f = &fns[i];
        if (!f->cc || !f->sig) continue; /* takes a struct */
        order[n++] = i;
        for (j = 0; j < f->nreal; j++) {
            char kind[8];
            int type[8], m = places(f->sig, kind, type), k;
            for (k = 0; k < (*f->sig == '?' ? 4 : m); k++)
                if (isRam(f->real[j][k]) && (kind[k] == 'p' || kind[k] == '?' || *f->sig == '?')) toPool(0, f->real[j][k]), toPool(kind[k] == 'p' ? type[k] : 0, f->real[j][k]);
        }
    }
    qsort(order, n, sizeof *order, byAddress);
    fuzzing = 1;
    times = 0;
    for (i = 0; i < n; i++) {
        Fn *f = &fns[order[i]];
        int ngood = 0, differ = f->differ, left = f->left;
        u64 first = total;
        if (f->hook) continue;
        coverSize = i + 1 < n ? (fns[order[i + 1]].orig - f->orig) >> 2 : 64;
        if (coverSize > 16384) coverSize = 16384;
        memset(covered, 0, sizeof covered);
        seed = f->orig | 1;
        f->fewest = 99;
        for (t = 0; t < cases && total - first < 6000000; t++) {
            Case k;
            jmp_buf here;
            Cpu before;
            volatile int ends = 0;
            size_t mark;
            if (t < f->nreal) {
                memset(&k, 0, sizeof k);
                memcpy(k.w, f->real[t], sizeof k.w), memcpy(k.f, f->realF[t], sizeof k.f);
            } else if (ngood && rnd(5)) k = good[rnd(2) ? ngood - 1 : (int) rnd(ngood)], change(&k, f);
            else memset(&k, 0, sizeof k), makeArgs(&k, f);
            nlog = 0, steps = 0;
            stepLimit = 400000;
            memset(&c, 0, sizeof c);
            c.fcr = 0x01000800, c.count = 1000;
            c.r[29] = (s32) (STACK_TOP - 0x1000), c.r[31] = (s32) RETURN;
            for (j = 16; j < 24; j++) c.r[j] = (s32) (0x11110000 + j);
            for (j = 0; j < 8; j++) {
                if (j < 4) c.r[4 + j] = (s32) k.w[j];
                put(STACK_TOP - 0x1000 + 4 * j, k.w[j]); /* the first four too: old GCCs pass small structs there */
            }
            for (j = 0; j < 4; j++) c.f[12 + j] = k.f[j];
            if (plain(f->at) != f->orig) /* a file run through the TLB: put it there */
                for (j = 0; j < 32; j++) map(j, 0, (f->at & ~0x3FFFFu) + j * 0x2000, (f->orig - f->at + (f->at & ~0x3FFFFu) + j * 0x2000) & 0x7FFFFF, (f->orig - f->at + (f->at & ~0x3FFFFu) + j * 0x2000 + 0x1000) & 0x7FFFFF);
            trap = &here;
            if (setjmp(here) == 0) for (j = 0; j < k.np; j++) wrRaw(k.poke[j].a, k.poke[j].n, k.poke[j].v);
            before = c;
            mark = nlog;
            f->tried++;
            newCover = 0;
            covering = f, reading = 0, nreads[0] = 0;
            trap = &here;
            if (setjmp(here) == 0) run(f->at, RETURN, STACK_TOP - 0x1000, 0, 1), ends = 1;
            covering = NULL, reading = -1;
            undo(mark);
            if (ends) {
                f->ended++;
                c = before;
                f->differ = 0;
                steps = 0, stepLimit = 1000000;
                trap = &here;
                if (setjmp(here) == 0) check(f);
                else undo(mark);
                reading = -1, poisoned = 0;
                if (f->differ) {
                    f->bad++;
                    if (k.np < f->fewest) {
                        char *p = f->badText = realloc(f->badText, 1200);
                        f->fewest = k.np;
                        p += sprintf(p, "%s | args %08x %08x %08x %08x f12 %08x f14 %08x", fuzzText, k.w[0], k.w[1], k.w[2], k.w[3], k.f[0], k.f[2]);
                        for (j = 0; j < k.np; j++) p += sprintf(p, ", %08x:%d=%x", k.poke[j].a, k.poke[j].n, k.poke[j].v);
                    }
                }
                if (newCover || t < f->nreal) {
                    int a, b;
                    k.nread = 0;
                    for (a = 0; a < nreads[0] && k.nread < 64; a++)
                        for (b = 0; b < nreads[1]; b++)
                            if (reads[0][a].a == reads[1][b].a && reads[0][a].n <= 4) { k.read[k.nread++] = reads[0][a]; break; }
                    good[ngood < 48 ? ngood++ : (int) rnd(48)] = k;
                }
            }
            undo(0);
        }
        f->differ = differ, f->left = left;
        for (j = 0; j < coverSize; j++) reached += covered[j];
        size += coverSize;
        if (f->bad) printf("FUZZ %s %s %d of %d (%d changed) | %s\n", f->name, objs[f->obj].name, f->bad, f->ended, f->fewest, f->badText);
        if (f->ended) printf("TRIED %s\n", f->name);
    }
    fuzzing = 0;
    printf("COVERED %ld of %ld\n", reached, size);
    free(order);
}

static u32 hex(const char *s) { return s ? strtoul(s, NULL, 16) : 0; }
static uint8_t *slurp(const char *p, long *n) {
    FILE *f = fopen(p, "rb");
    uint8_t *b;
    if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END), *n = ftell(f), rewind(f);
    b = malloc(*n + 1);
    if (fread(b, 1, *n, f) != (size_t) *n) exit(2);
    fclose(f);
    return b;
}
static void space(u32 a, u32 n) {
    u32 p;
    for (p = a >> 16; n && p <= (a + n - 1) >> 16; p++)
        if (!page[p]) page[p] = calloc(1, 65536);
}

int main(int argc, char **argv) {
    static char line[4096];
    FILE *in = argc > 1 ? fopen(argv[1], "r") : stdin;
    char *lastPath = NULL;
    uint8_t *last = NULL;
    long lastN = 0;
    int i;
    if (!in) return 2;
    traced = getenv("SHADOW_CALLS");
    if (getenv("SHADOW_WATCH")) watch = strtoul(getenv("SHADOW_WATCH"), NULL, 16);
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    setvbuf(stdout, NULL, _IOLBF, 0);
    space(STACK_LOW, 0x100000);
    while (fgets(line, sizeof line, in)) {
        char *k = strtok(line, " \n"), *x[12] = {0};
        for (i = 0; i < 12 && (x[i] = strtok(NULL, " \n")); i++) ;
        if (!k) continue;
        if (!strcmp(k, "fr1")) fr1 = 1;
        else if (!strcmp(k, "tlb")) map(hex(x[0]), hex(x[1]), hex(x[2]), hex(x[3]), hex(x[4]));
        else if (!strcmp(k, "ram")) {
            long n;
            uint8_t *b = slurp(x[0], &n);
            space(0x80000000u, n);
            for (i = 0; i < n >> 16; i++) memcpy(page[0x8000 + i], b + (i << 16), 65536);
            free(b);
        } else if (!strcmp(k, "rom")) rom = slurp(x[0], &romSize);
        else if (!strcmp(k, "zero")) space(hex(x[0]), hex(x[1]));
        else if (!strcmp(k, "load")) {
            u32 a = hex(x[0]), off = hex(x[2]), n = hex(x[3]), j;
            if (!lastPath || strcmp(lastPath, x[1])) {
                free(last), free(lastPath);
                last = slurp(x[1], &lastN), lastPath = strdup(x[1]);
            }
            space(a, n);
            for (j = 0; j < n && off + j < (u32) lastN; j++) *at(a + j) = last[off + j];
        } else if (!strcmp(k, "obj")) {
            objs = realloc(objs, (nobj + 1) * sizeof *objs);
            memset(&objs[nobj], 0, sizeof *objs);
            objs[nobj++].name = strdup(x[0]);
        } else if (!strcmp(k, "fn")) {
            Fn *f = addFn(hex(x[0]));
            f->cc = hex(x[1]), f->ret = x[2][0], f->name = strdup(x[3]), f->args = x[4] ? atoi(x[4]) : 8, f->obj = nobj - 1;
            f->sig = x[5] ? strdup(x[5]) : NULL, f->at = x[6] ? hex(x[6]) : f->orig;
        } else if (!strcmp(k, "hook")) {
            static const char *kinds[] = {"", "ret", "recv", "send", "pidma", "epidma", "count", "time", "map", "unmap"};
            Fn *f = addFn(plain(hex(x[0])));
            for (i = 1; i < 10; i++) if (!strcmp(kinds[i], x[1])) f->hook = i;
            f->value = hex(x[2]);
        } else if (!strcmp(k, "loop")) {
            jmp_buf here;
            int n = atoi(x[2]);
            size_t m;
            memset(&c, 0, sizeof c);
            c.fcr = 0x01000800;
            c.count = 1000;
            c.r[29] = (s32) (STACK_TOP - 0x400), c.r[31] = (s32) RETURN;
            trap = &here;
            i = 0;
            if (setjmp(here) == 0) {
                loopEntry = hex(x[0]), loopHead = hex(x[1]);
                nlog = 0, steps = 0, stepLimit = 100000000ull;
                run(loopEntry, RETURN, STACK_TOP - 0x400, 0, 1);
                loopEntry = 0, loopSp = c.r[29];
                for (m = nlog; m-- > 0;)
                    if (wlog[m].addr < STACK_LOW || wlog[m].addr >= STACK_TOP) put(wlog[m].addr, wlog[m].old);
                tracing = traced && !strcmp(traced, "loop"); /* SHADOW_CALLS=loop */
                for (; i < n; i++) nlog = 0, steps = 0, run(loopHead, RETURN, loopSp, 1, 1);
            } else printf("END in the loop at %s: %s (ra %08x)\n", x[1], why, (u32) c.r[31]);
            loopEntry = loopHead = 0;
            printf("RAN %s %d of %d times\n", x[1], i, n);
        } else if (!strcmp(k, "poke")) put(hex(x[0]), hex(x[1]));
        else if (!strcmp(k, "fuzz")) fuzz(atoi(x[0]));
        else if (!strcmp(k, "message")) {
            message = hex(x[0] + (x[0][0] == '&'));
            if (x[0][0] == '&') put(STACK_TOP + 0x100, message << 16), message = STACK_TOP + 0x100;
        } else if (!strcmp(k, "times")) times = atoi(x[0]);
        else if (!strcmp(k, "call")) {
            int n = atoi(x[1]), j;
            static u32 returned;
            for (i = 0; i < n; i++) {
                jmp_buf here;
                u32 args[8] = {0}, to;
                for (j = 0; j < 8 && x[2 + j]; j++) args[j] = !strcmp(x[2 + j], "=") ? returned : hex(x[2 + j]);
                if (x[0][0] == '*') to = peek(hex(x[0] + 1) + 4 * (peek(hex(strchr(x[0], '[') + 1) & ~3u) >> (hex(strchr(x[0], '[') + 1) & 2 ? 0 : 16) & 0xFFFF));
                else to = hex(x[0]);
                memset(&c, 0, sizeof c);
                c.fcr = 0x01000800;
                c.count = 1000 * (i + 1);
                c.r[29] = (s32) (STACK_TOP - 0x400), c.r[31] = (s32) RETURN;
                for (j = 0; j < 8; j++)
                    if (j < 4) c.r[4 + j] = (s32) args[j];
                    else put(STACK_TOP - 0x400 + 4 * j, args[j]);
                c.f[12] = c.r[4], c.f[14] = c.r[5];
                nlog = 0, steps = 0, stepLimit = 100000000ull;
                trap = &here;
                if (setjmp(here) == 0) run(to, RETURN, STACK_TOP - 0x400, 1, 0), returned = c.r[2];
                else {
                    printf("END in %s: %s (ra %08x)\n", x[0], why, (u32) c.r[31]);
                    break;
                }
            }
            printf("RAN %s %d of %d times\n", x[0], i, n);
        }
    }
    {
        int seen = 0, same = 0, checks = 0;
        for (i = 0; i < nfn; i++)
            if (fns[i].cc && fns[i].seen) seen++, checks += fns[i].seen, same += !fns[i].differ;
        for (i = 0; i < nfn; i++)
            if (fns[i].left) printf("LEFT %s %08x %08x %08x\n", fns[i].name, fns[i].leftAt, fns[i].leftO, fns[i].leftC);
        for (i = 0; i < nfn; i++)
            if (fns[i].differ) printf("COUNT %s %d of %d\n", fns[i].name, fns[i].differ, fns[i].seen);
        for (i = 0; i < nfn; i++)
            if (fns[i].cc && fns[i].seen) printf("SEEN %s\n", fns[i].name);
        printf("TOTAL %d functions called, %d calls compared, %d functions the same\n", seen, checks, same);
    }
    return 0;
}
