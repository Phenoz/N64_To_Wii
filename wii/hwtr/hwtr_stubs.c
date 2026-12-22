/* Hot Wheels Turbo Racing on the n64rt runtime: the N64 image, the branches
   that make N64 function addresses callable, and the pieces the runtime
   does differently. As wii/elmola/elmola_stubs.c. */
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

/* The program as the N64 loads it (ROM 0x1000 -> 0x80060400: the entry,
   the code, the RSP microcode, the data), then its BSS (0x80101E70 to
   0x8014ECD0) and the RAM above it the game's heaps use, to the top of
   4 MB (the decomp's build/hotwheelsturbo.map: main_ROM_END,
   main_BSS_START). */
#define IMAGE_LO 0x80060400u
#define IMAGE_ROM 0x1000u
#define IMAGE_DATA_END 0x80101E70u
#define IMAGE_HI 0x80400000u

/* gen_syms.py: every N64 function's address and its Wii function. */
extern const struct { unsigned int n64; void *wii; } n64rt_trampolines[];

/* The game's main (src/boot.c, built as hwtr_main: the Wii program has its
   own main). The N64 entry point clears the BSS and jumps to it. */
extern void hwtr_main(void);

void hwtr_entry(void *arg) {
    unsigned int i, n = 0;
    (void)arg;
    memcpy((void *)IMAGE_LO, plat_rom + IMAGE_ROM, IMAGE_DATA_END - IMAGE_LO);
    memset((void *)IMAGE_DATA_END, 0, IMAGE_HI - IMAGE_DATA_END);
    for (i = 0; n64rt_trampolines[i].n64 != 0; i++, n++) {
        u32 *at = (u32 *)n64rt_trampolines[i].n64;
        s32 d = (s32)((u32)n64rt_trampolines[i].wii - n64rt_trampolines[i].n64);
        *at = 0x48000000u | ((u32)d & 0x03FFFFFCu);
    }
    sync_code(IMAGE_LO, IMAGE_DATA_END);
    plat_log("hwtr: N64 image loaded, %u function addresses branch to the Wii build", n);
    hwtr_main();
}

/* n_audio's frame and setup calls (libmus's audio thread, src/libmus): the
   runtime's mixer, as for the classic library (audio_naudio.c,
   N64RT_AUDIO_CLASSIC). */
Acmd *n_alAudioFrame(Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen) {
    return alAudioFrame(cmdList, cmdLen, outBuf, outLen);
}
void n_alInit(void *g, ALSynConfig *c) {
    static ALGlobals glob;
    (void)g;
    alInit(&glob, c);
}
void n_alClose(void *g) { (void)g; }

/* libultra's boot variable osRomBase (0x80000308 on the N64). */
void *osRomBase = (void *)0xB0000000u;

/* osDpSetNextBuffer: RDP-only tasks; the runtime draws each graphics task
   whole, so there is nothing to start. */
s32 osDpSetNextBuffer(void *buf, u64 size) { (void)buf; (void)size; return 0; }

void osSyncPrintf(const char *fmt, ...) { (void)fmt; }

/* osInitialize: the runtime sets up what it needs before the entry (its
   headers have the 2.0K macro form; the decomp's, 2.0J, the function). */
#undef osInitialize
void osInitialize(void) {}
/* 4 MB: with more the game puts a heap at 0x80400000 (src/memory.c), where
   the Wii program is. */
u32 osGetMemSize(void) { return 0x400000; }
s32 osAfterPreNMI(void) { return 0; }

/* The VI mode and status: the Controller Pak error screen saves and
   restores them (src/mesh.c) and the start reads the mode
   (src/game_init.c). NTSC low-resolution, anti-aliased, as the game sets. */
u32 osViGetCurrentMode(void) { return OS_VI_NTSC_LAN1; }
u32 osViGetStatus(void) { return 0x3216; }

/* libultra's scheduler, for libmus's own audio client (src/libmus/
   aud_sched.c): the game's sound driver runs its tasks through NuSystem's
   scheduler instead (src/audio_task.c), so this is not reached. */
#include <PR/sched.h>
void osScAddClient(OSSched *sc, OSScClient *c, OSMesgQueue *msgQ) {
    (void)sc; (void)c; (void)msgQ;
    plat_log("hwtr: osScAddClient reached (libmus's own scheduler client)");
}
OSMesgQueue *osScGetCmdQ(OSSched *sc) {
    static OSMesgQueue q;
    static OSMesg m[8];
    (void)sc;
    plat_log("hwtr: osScGetCmdQ reached (libmus's own scheduler client)");
    if (q.msg == NULL) osCreateMesgQueue(&q, m, 8);
    return &q;
}

/* KMC's memset with the length and value swapped (src/libc/memset.c, whose
   memset gives way to newlib's: see the Makefile, LIBC_DROP). */
void setmem(void *s, unsigned n, int c) { memset(s, c, n); }

/* libultra's and KMC's helpers the game calls whose source is not built here:
   without these the names resolved to the N64 image's MIPS code
   (gen_syms.py, PROVIDE at the N64 address): nuContDataGet's bcopy. */
#include <math.h>
void bcopy(const void *src, void *dst, int n) { memmove(dst, src, n); }
int bcmp(const void *a, const void *b, int n) { return memcmp(a, b, n) != 0; }
/* GCC turns (float)sqrt(x) into sqrtf(x), which is this function: the
   volatile double keeps sqrt (Hybrid Heaven's hh_sqrtf looped that way). */
float sqrtf(float x) {
    volatile double d;
    if (!(x > 0.0f)) return 0.0f;
    d = sqrt(x);
    return (float)d;
}
