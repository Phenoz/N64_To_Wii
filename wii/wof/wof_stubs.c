/* Wheel of Fortune on the n64rt runtime: the N64 image and the branches
   that make N64 function addresses callable (as wii/elmola/elmola_stubs.c:
   the same author's decomp, no symbol file, the program's data taken from
   the ROM at its N64 addresses). */
#include <ultra64.h>
#include <libaudio.h>
#include <string.h>
#include "plat.h"

/* Store data and drop stale instructions for a range of new code. */
static void sync_code(u32 lo, u32 hi) {
    u32 a;
    for (a = lo & ~31u; a < hi; a += 32) __asm__ volatile("dcbst 0,%0\n\tsync\n\ticbi 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync\n\tisync" : : : "memory");
}

/* The program as loaded on the N64 (ROM 0x1000 -> 0x80000400): code to
   0x8004B718, its data (with the RSP microcode's), more code from 0x800887D8,
   then the BSS (0x800A5078 to 0x800FB898, cleared by the entry point
   func_80000400) and the RAM above it the game uses, to the top of 4 MB.
   Below 0x80003400 the Wii keeps its exception vectors and system globals;
   that part of the image is code only. */
#define IMAGE_LO 0x80003400u
#define IMAGE_ROM (0x1000u + (IMAGE_LO - 0x80000400u))
#define IMAGE_DATA_END 0x800A5078u
#define IMAGE_HI 0x80400000u
/* The data between the two code ranges, less the RSP microcode's data
   (0x80082BC8: two graphics microcodes' and the audio's). */
#define DATA_LO 0x8004B718u
#define DATA_HI 0x800887D8u
#define UCODE_DATA_LO 0x80082BC8u
#define UCODE_DATA_HI 0x80084000u

/* The image below 0x80003400, where the Wii keeps its own things: after
   the entry point (0x80000400-0x80000440), the game's read-only data
   (strings, float constants, switch tables) to 0x80002348, then code. D_
   names there point here (gen_syms.py). */
#define LOWDATA_LO 0x80000440u
#define LOWDATA_HI 0x80002348u
u8 wof_lowimage[IMAGE_LO - 0x80000400u] __attribute__((aligned(32)));

/* gen_syms.py: every N64 function's address and its Wii function. */
extern const struct { unsigned int n64; void *wii; } n64rt_trampolines[];
extern const struct { unsigned int n64; void *wii; } n64_low_funcs[];

/* What the N64 entry point calls after clearing the BSS: osInitialize, then
   the idle thread. */
extern void wof_boot(void) __asm__("func_80006328");

void wof_entry(void *arg) {
    unsigned int i, n = 0, lowptrs = 0, lowdata = 0;
    u32 *p;
    (void)arg;
    memcpy((void *)IMAGE_LO, plat_rom + IMAGE_ROM, IMAGE_DATA_END - IMAGE_LO);
    memcpy(wof_lowimage, plat_rom + 0x1000u, sizeof wof_lowimage);
    memset((void *)IMAGE_DATA_END, 0, IMAGE_HI - IMAGE_DATA_END);
    /* A call through an N64 function address (a pointer kept in the game's
       data) runs a PowerPC branch to the Wii function. */
    for (i = 0; n64rt_trampolines[i].n64 != 0; i++, n++) {
        u32 *at = (u32 *)n64rt_trampolines[i].n64;
        s32 d = (s32)((u32)n64rt_trampolines[i].wii - n64rt_trampolines[i].n64);
        *at = 0x48000000u | ((u32)d & 0x03FFFFFCu);
    }
    /* Pointers in the data to functions below 0x80003400: to the Wii
       functions; to the read-only data there: into the copy. */
    for (p = (u32 *)DATA_LO; p < (u32 *)DATA_HI; p++) {
        if ((u32)p >= UCODE_DATA_LO && (u32)p < UCODE_DATA_HI) continue;
        if (*p < 0x80000400u || *p >= IMAGE_LO) continue;
        if (*p >= LOWDATA_LO && *p < LOWDATA_HI) {
            *p = (u32)wof_lowimage + (*p - 0x80000400u);
            lowdata++;
            continue;
        }
        for (i = 0; n64_low_funcs[i].n64 != 0; i++)
            if (*p == n64_low_funcs[i].n64) {
                *p = (u32)n64_low_funcs[i].wii;
                lowptrs++;
            }
    }
    sync_code(IMAGE_LO, IMAGE_DATA_END);
    /* libultra's osClockRate (D_80084218, 62.5 MHz in the image):
       osInitialize makes it the CPU counter's rate (3/4 of it); the runtime's
       osInitialize leaves the image alone. The game divides osGetTime by it
       for seconds (the idle pause after 30 s without input, the attract
       demo's 30 s, the bonus round's 20-second clock), which ran 4/3 long. */
    {
        extern u64 D_80084218;
        D_80084218 = D_80084218 * 3 / 4;
    }
    plat_log("wof: N64 image loaded, %u function addresses branch to the Wii build, data pointers moved: %u to low "
             "functions, %u to low read-only data", n, lowptrs, lowdata);
    wof_boot();
}

/* libultra's alInit records its globals (the sound and sequence players use
   alGlobals->drvr); the runtime's does not (wof_lib.c's func_8003A5C4 calls
   this first). */
ALGlobals *alGlobals;
void wof_set_al_globals(ALGlobals *g) {
    if (alGlobals == NULL) alGlobals = g;
}

/* libultra's quiet NaN (its maths data), returned by the gu sinf/cosf. */
union { u32 bits; float f; } const wof_qnan __asm__("__libm_qnan_f") = { 0x7F810000u };

/* The scheduler's RDP-only tasks (__scExec): the runtime draws a display
   list as one task, with no separate RDP buffer. */
s32 osDpSetNextBuffer(void *buf, u64 size) {
    (void)buf;
    (void)size;
    return 0;
}
