/* Hybrid Heaven on the n64rt runtime: the N64 image, the branches that make
   N64 function addresses callable (main's at the start, each overlay's when
   the game loads it), and the pieces the runtime does differently. As
   wii/hwtr/hwtr_stubs.c, with overlays. */
#include <ultra64.h>
#include <string.h>
#include "plat.h"

/* Store data and drop stale instructions for a range of new code. */
static void sync_code(u32 lo, u32 hi) {
    u32 a;
    for (a = lo & ~31u; a < hi; a += 32) __asm__ volatile("dcbst 0,%0\n\tsync\n\ticbi 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync\n\tisync" : : : "memory");
}

/* main as the N64 boot code loads it: uncompressed at ROM 0x1060, linked
   at 0x80000460 (the decomp's .main: code, the RSP microcode, the data),
   then its BSS (.main_bss, 0x8004DBD0-0x800CE990) and the RAM above, which
   the overlay slots and the heaps use, to the top of 4 MB. Below
   0x80003400 the Wii keeps its exception vectors and system globals: the
   functions there are only in the Wii build. */
#define MAIN_LO 0x80000460u
#define MAIN_ROM 0x1060u
#define IMAGE_LO 0x80003400u
#define IMAGE_DATA_END 0x8004DBD0u
#define IMAGE_HI 0x80400000u
/* main's data, after its code and the F3DEX microcode's text
   (gGspF3dexFifoText, 0x800351A0, 5008 bytes). */
#define DATA_LO 0x80036530u

typedef struct { unsigned int n64; void *wii; } Tramp;
/* gen_syms.py: main's function addresses and their Wii functions, those
   below 0x80003400, and each code overlay's (by file number), with the
   range each overlay is linked at. */
extern const Tramp n64rt_trampolines[], n64_low_funcs[];
extern const Tramp *const hh_ovl_tramps[625];
extern const unsigned int hh_ovl_range[625][2];

/* The game's main (src/main/80001060.c, built as hh_main: the Wii program
   has a main). The N64 entry point clears the BSS and jumps to it. */
extern void hh_main(void);

static void write_branches(const Tramp *t, u32 delta) {
    for (; t->n64 != 0; t++) {
        u32 *at = (u32 *)(t->n64 + delta);
        s32 d = (s32)((u32)t->wii - (u32)at);
        *at = 0x48000000u | ((u32)d & 0x03FFFFFCu);
    }
}

/* Words in [lo, hi) equal to a low function's address: the Wii function. */
static unsigned int move_low_pointers(u32 lo, u32 hi) {
    unsigned int i, n = 0;
    u32 *p;
    for (p = (u32 *)lo; p < (u32 *)hi; p++) {
        if (*p < MAIN_LO || *p >= IMAGE_LO) continue;
        for (i = 0; n64_low_funcs[i].n64 != 0; i++)
            if (*p == n64_low_funcs[i].n64) {
                *p = (u32)n64_low_funcs[i].wii;
                n++;
            }
    }
    return n;
}

void hh_entry(void *arg) {
    unsigned int n = 0, lowptrs;
    (void)arg;
    memcpy((void *)IMAGE_LO, plat_rom + MAIN_ROM + (IMAGE_LO - MAIN_LO), IMAGE_DATA_END - IMAGE_LO);
    memset((void *)IMAGE_DATA_END, 0, IMAGE_HI - IMAGE_DATA_END);
    while (n64rt_trampolines[n].n64 != 0) n++;
    write_branches(n64rt_trampolines, 0);
    lowptrs = move_low_pointers(DATA_LO, IMAGE_DATA_END);
    sync_code(IMAGE_LO, IMAGE_DATA_END);
    plat_log("hh: N64 image loaded, %u function addresses branch to the Wii build, %u data pointers to low functions moved",
             n, lowptrs);
    hh_main();
}

/* The game's loaders (fileLoad, fileLoadStep: src/main/80004310.c) call
   this after each file. A code overlay gets branches at its function
   addresses, its data's pointers to low functions are moved, and its
   statics are reset. A copy loaded away from its link address is not run
   (its own pointers would be wrong on the N64 too): it is logged and left
   alone. */
typedef struct { void *at; unsigned int size; const unsigned char *init; } HHStatic;
extern const HHStatic *const hh_ovl_statics[625];

void hh_overlay_loaded(s32 file, u8 *ram, u8 *end) {
    const Tramp *t;
    const HHStatic *st;
    u32 lo, delta;
    if (file < 1 || file >= 625 || (t = hh_ovl_tramps[file]) == NULL) return;
    lo = hh_ovl_range[file][0];
    delta = (u32)ram - lo;
    /* A copy away from the link address is read as data (file 24 at the
       heap top, fileLoadAlloc, while the stage runs its other copy): no
       branches in it, and the running copy's statics stay. */
    if (delta != 0) {
        plat_log("hh: overlay file %d read at %p (linked at %08x): left as data", (int)file, ram, lo);
        return;
    }
    write_branches(t, 0);
    move_low_pointers((u32)ram, (u32)end);
    sync_code((u32)ram, (u32)end);
    /* Its statics, which stay in the Wii program: their first values, as
       the load gives them on the N64 (hh_ovl_objs.py). */
    if ((st = hh_ovl_statics[file]) != NULL)
        for (; st->at != NULL; st++) {
            if (st->init) memcpy(st->at, st->init, st->size);
            else memset(st->at, 0, st->size);
        }
}

void osSyncPrintf(const char *fmt, ...) { (void)fmt; }

/* osInitialize: the runtime sets up what it needs before the entry (its
   headers have the 2.0K macro form; the decomp's, 2.0J, the function). */
#undef osInitialize
void osInitialize(void) {}
/* 4 MB: files 3 and 6 (the high-resolution framebuffers, 0x80400000 up)
   are for the Expansion Pak, where the Wii program is. */
u32 osGetMemSize(void) { return 0x400000; }
s32 osAfterPreNMI(void) { return 0; }

/* libultra functions the game calls by address whose libultra source is
   not built here (gen_syms.py, WII_NAMES). */
#include <math.h>
/* The game's sqrtf is this function (gen_syms.py, WII_NAMES), and GCC turns
   (float)sqrt(x) into sqrtf(x): it branched to itself forever (the stage
   set-up after the logo, baseInitStage). The volatile double keeps sqrt. */
float hh_sqrtf(float x) {
    volatile double d;
    if (!(x > 0.0f)) return 0.0f;
    d = sqrt(x);
    return (float)d;
}
void hh_bzero(void *p, int n) { memset(p, 0, n); }
void hh_bcopy(const void *src, void *dst, int n) { memmove(dst, src, n); }
int _bcmp(const void *a, const void *b, int n) { return memcmp(a, b, n) != 0; }
u64 hh_ull_div(u64 a, u64 b) { return a / b; }
s64 hh_ll_mul(s64 a, s64 b) { return a * b; }
double hh_ull_to_d(u64 x) { return (double)x; }
u64 hh_d_to_ull(double x) { return (u64)x; }
u32 hh_osDisableInt(void) { return plat_lock(); }
void hh_osRestoreInt(u32 state) { plat_unlock(state); }

/* The reverb's parameters: the runtime's synthesizer has its own effect,
   set up once (audio_naudio.c). */
#include <libaudio.h>
ALFxRef alSynGetFXRef(ALSynth *s, s16 bus, s16 index) {
    (void)s; (void)bus; (void)index;
    return NULL;
}
extern void n64rt_audio_fx_param(int id, s32 v);
void alSynSetFXParam(ALSynth *s, ALFxRef fx, s16 paramID, void *param) {
    (void)s; (void)fx;
    n64rt_audio_fx_param(paramID, *(s32 *)param);
}

/* The SRAM/flash handle: Hybrid Heaven saves to the Controller Pak; the
   handle is only set up. */
s32 osEPiLinkHandle(OSPiHandle *h) { (void)h; return 0; }

/* The N64's whole rule for decals (gfx_gx.c): the versus menu draws a
   coloured box round the part of a new fighter that has not come up yet,
   as a decal: only its line across the body shows. */
const int n64rt_decals_both_sides = 1;
