/* Jeopardy! on the n64rt runtime: the N64 image, the branches that make N64
   function addresses callable, and the pieces the decomp has as assembly or
   that the runtime does differently. As wii/elmola/elmola_stubs.c and
   wii/rugrats/rugrats_stubs.c (the same author's decomps). */
#include <ultra64.h>
#include <string.h>
#include <stdio.h>
#include "plat.h"

/* Store data and drop stale instructions for a range of new code. */
static void sync_code(u32 lo, u32 hi) {
    u32 a;
    for (a = lo & ~31u; a < hi; a += 32) __asm__ volatile("dcbst 0,%0\n\tsync\n\ticbi 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync\n\tisync" : : : "memory");
}

/* The program as loaded on the N64 (ROM 0x1000 -> 0x80000400: code, then
   data, with more game code after the data, 0x80076178-0x80092A04), its
   BSS (0x80092A08 to 0x80156F68) and the RAM above it the game uses, to the
   top of 4 MB. Below 0x80003400 the Wii keeps its exception vectors and
   system globals. */
#define IMAGE_LO 0x80003400u
#define IMAGE_ROM (0x1000u + (IMAGE_LO - 0x80000400u))
#define IMAGE_DATA_END 0x80092A08u
#define IMAGE_HI 0x80400000u
/* The data (after libultra's code). */
#define DATA_LO 0x8004DDF8u

/* The image below 0x80003400: the entry, the game's rodata (0x8000043C to
   0x80002638: strings, constants, jump tables) and three game functions.
   D_ names there point here (gen_syms.py), and so do the data's pointers
   to it (the entry moves them). */
u8 jeopardy_lowimage[IMAGE_LO - 0x80000400u] __attribute__((aligned(32)));
#define LOW_RODATA_LO 0x8000043Cu
#define LOW_RODATA_HI 0x80002638u

/* gen_syms.py: every N64 function's address and its Wii function. */
extern const struct { unsigned int n64; void *wii; } n64rt_trampolines[];

/* What the N64 entry point jumps to, after clearing the BSS: osInitialize,
   then the idle thread. */
extern void jeopardy_boot(void) __asm__("func_80035F50");
extern u64 D_80072338; /* osClockRate */

void jeopardy_entry(void *arg) {
    unsigned int i, n = 0, lowptrs = 0;
    u32 *p;
    (void)arg;
    memcpy((void *)IMAGE_LO, plat_rom + IMAGE_ROM, IMAGE_DATA_END - IMAGE_LO);
    memcpy(jeopardy_lowimage, plat_rom + 0x1000u, sizeof jeopardy_lowimage);
    memset((void *)IMAGE_DATA_END, 0, IMAGE_HI - IMAGE_DATA_END);
    for (i = 0; n64rt_trampolines[i].n64 != 0; i++, n++) {
        u32 *at = (u32 *)n64rt_trampolines[i].n64;
        s32 d = (s32)((u32)n64rt_trampolines[i].wii - n64rt_trampolines[i].n64);
        *at = 0x48000000u | ((u32)d & 0x03FFFFFCu);
    }
    /* Pointers in the data to the low rodata: two string tables (contestant
       names at 0x80055DF8, the keyboard's words at 0x800583A4), 158 words,
       all of them relocations in the decomp's data units. The scan finds
       exactly those in this ROM. */
    for (p = (u32 *)DATA_LO; p < (u32 *)IMAGE_DATA_END; p++)
        if (*p >= LOW_RODATA_LO && *p < LOW_RODATA_HI) {
            *p = (u32)jeopardy_lowimage + (*p - 0x80000400u);
            lowptrs++;
        }
    sync_code(IMAGE_LO, IMAGE_DATA_END);
    /* libultra's osClockRate (D_80072338, 62.5 MHz in the image; the ROM
       header gives none): osInitialize makes it the CPU counter's rate (3/4
       of it). The runtime's osInitialize leaves the image alone, and the
       game's timers (func_800192F8: osGetTime in half-seconds of this rate)
       ran 4/3 long: the legal screen and the GameTek logo stayed half a
       second too long each. As Rugrats. */
    D_80072338 = D_80072338 * 3 / 4;
    plat_log("jeopardy: N64 image loaded, %u function addresses branch to the Wii build, %u data pointers to low rodata moved",
             n, lowptrs);
    jeopardy_boot();
}

/* func_80018DEC (asm/main/func_80018DEC.s, hand-written): a display-list
   callback (func_80027504's) that sets three directional lights and the
   ambient light, then calls the object's own list (its word at 0x48).
   Fast3D commands: G_MOVEWORD G_MW_NUMLIGHT (NUMLIGHTS_3), G_MOVEMEM
   G_MV_L0..L3, G_DL. Its code starts at 0x80018DF0, which is the address
   the game passes. */
extern u32 *D_800E0F4C; /* the display list being written */
extern u8 D_80050788[], D_80050790[], D_800507A0[], D_800507B0[];
void jp_set_lights(u8 *obj, s32 unused) __asm__("D_80018DF0");
void jp_set_lights(u8 *obj, s32 unused) {
    u32 *g;
    (void)unused;
#define EMIT(w0, w1) (g = D_800E0F4C, D_800E0F4C = g + 2, g[0] = (w0), g[1] = (u32)(w1))
    EMIT(0xBC000002u, 0x80000080u);
    EMIT(0x03860010u, D_80050790);
    EMIT(0x03880010u, D_800507A0);
    EMIT(0x038A0010u, D_800507B0);
    EMIT(0x038C0010u, D_80050788);
    EMIT(0x06000000u, *(u32 *)(obj + 0x48));
#undef EMIT
}

/* libultra's boot variable osRomBase (0x80000308 on the N64). */
void *osRomBase = (void *)0xB0000000u;

/* osPiGetStatus: the runtime's cartridge reads finish at once. */
u32 osPiGetStatus(void) { return 0; }

/* func_8003ABCC: a write to the development host through KMC's debug
   monitor (PARTNER), which the game makes when a frame's display list
   outgrows 0x8000 bytes (func_800092DC). Logged instead. */
s32 jp_host_write(s32 fd, const char *buf, u32 size) __asm__("func_8003ABCC");
s32 jp_host_write(s32 fd, const char *buf, u32 size) {
    plat_log("jeopardy: host write (fd %d): %.*s", (int)fd, (int)size, buf);
    return (s32)size;
}

/* libultra's alInit records its globals (the sound and sequence players use
   alGlobals->drvr); the runtime's does not, so the game's call comes here
   (names.txt). */
#include <libaudio.h>
ALGlobals *alGlobals;
void jp_alInit(ALGlobals *g, ALSynConfig *c);
void jp_alInit(ALGlobals *g, ALSynConfig *c) {
    if (alGlobals == NULL) alGlobals = g;
    alInit(g, c);
}

/* libultra's quiet NaN (its maths data), returned by the gu sinf/cosf. */
union { u32 bits; float f; } const jp_qnan __asm__("__libm_qnan_f") = { 0x7F810000u };

/* osDpSetNextBuffer: the scheduler's RDP-only tasks; the runtime draws each
   graphics task whole, so there is nothing to start. */
s32 osDpSetNextBuffer(void *buf, u64 size) { (void)buf; (void)size; return 0; }
