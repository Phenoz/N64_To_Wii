/*
 * NuSystem / libultra / libmus replacement for natively-run N64 decomps.
 *
 * Compiled against the N64 SDK headers so every prototype and struct layout
 * matches what the game was built with. Talks to the host only through plat.h.
 *
 * Current state: ROM reads, SRAM and controllers are real; graphics tasks go
 * to the F3DEX2 interpreter (gfx_f3dex2.c); audio is silent; no Controller Pak.
 */
#include <ultra64.h>
#include <nusys.h>
#include <libmus.h>

#include "gfx.h"
#include "plat.h"

/* See plat.h: n64rt_retrace() sets the logic step rate. */
const int n64rt_has_speed_setting = 1;
#include "romfix.h"

extern void *memcpy(void *, const void *, unsigned int);
extern void *memset(void *, int, unsigned int);

/* The game's entry point (NuSystem calls this from its idle thread). */
extern void mainproc(void *arg);

/* ------------------------------------------------------------------ */
/* Globals the game references directly                                 */
/* ------------------------------------------------------------------ */

NUSched nusched;
NUUcode *nuGfxUcode;
u16 **nuGfxCfb;
u16 *nuGfxCfb_ptr;
u32 nuGfxCfbNum;
u16 *nuGfxZBuffer;
NUGfxFunc nuGfxFunc;
NUGfxSwapCfbFunc nuGfxSwapCfbFunc;
NUGfxPreNMIFunc nuGfxPreNMIFunc;
OSContStatus nuContStatus[NU_CONT_MAXCONTROLLERS];

s32 osTvType = OS_TV_NTSC;
OSViMode osViModeTable[64];

/* RSP microcode images: only their addresses are stored in a table. */
long long int gspF3DEX2_fifoTextStart[1];
long long int gspF3DEX2_fifoDataStart[1];

/* ------------------------------------------------------------------ */
/* Statistics (so a stub build can prove the game is alive)             */
/* ------------------------------------------------------------------ */

static volatile u32 statRetraces;
static volatile u32 statGfxTasks;
static volatile u32 statGfxCmds;
static volatile u32 statSwaps;
unsigned int n64rt_frames_shown; /* for the freeze detector (plat_wii.c) */
static volatile u32 statRomReads;
static volatile u32 statRomBytes;

/* ------------------------------------------------------------------ */
/* Entry points called by the platform                                  */
/* ------------------------------------------------------------------ */

/* Rewrite the absolute N64 addresses stored in ROM data so they point at this
   build's copies of the same variables. */
static void apply_rom_fixups(void) {
    unsigned char *rom = (unsigned char *)plat_rom;
    unsigned int i, applied = 0, mismatched = 0;

    for (i = 0; i < n64rt_rom_fixup_count; i++) {
        const N64RtRomFixup *f = &n64rt_rom_fixups[i];
        unsigned char *p = rom + f->romOffset;
        u32 have, want = (u32)f->target;

        if (f->romOffset + 4 > plat_rom_size) {
            mismatched++;
            continue;
        }
        have = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
        if (have != f->n64Value) {
            mismatched++;
            continue;
        }
        p[0] = want >> 24;
        p[1] = want >> 16;
        p[2] = want >> 8;
        p[3] = want;
        applied++;
    }
    plat_log("n64rt: %u ROM pointer fix-ups applied, %u did not match", (unsigned)applied,
             (unsigned)mismatched);
    if (mismatched != 0) {
        plat_fatal("This ROM does not match the version this build was made for.");
    }
}

/* The game's variables live in the Wii program; its fixed buffers are N64
   addresses in otherwise unused memory. Clear that memory as a cold N64 has it
   (leaving the low system area alone). */
void n64rt_prepare_memory(void) { bzero((void *)0x80025C00, 0x80400000 - 0x80025C00); }

void n64rt_game_main(void) {
    apply_rom_fixups();
    plat_log("n64rt: starting game mainproc");
    mainproc((void *)0);
    plat_fatal("n64rt: mainproc returned");
}

/*
 * N64 pacing. The game's retrace callback draws a frame and requests a logic
 * step whenever the previous step has finished. It is written for one step
 * per retrace, but on the N64 a step plus drawing takes longer than that: the
 * game really runs at 30 steps a second, and the callback itself runs only
 * once per step (vblankCounter, which it increments, goes up by one per step
 * on the original ROM). The Wii finishes in time and would run both at 60.
 *
 * With stepBusy set, this retrace is skipped, as the N64 skips it. The
 * callback also reads the controllers and counts held buttons for the game's
 * auto-repeat, so calling it here would make held directions repeat twice as
 * fast as on the N64 (and every timer counted in callbacks run double speed).
 *
 * Not before the game's main loop is running (its first rand() call): the
 * start-up code waits on a once-a-second flag that is only up for a single
 * retrace, and at that point the N64 is not slowed by drawing either.
 */
void n64rt_retrace(int stepBusy) {
    statRetraces++;

    if (nuGfxFunc != NULL) {
        /* Tasks run synchronously here, so none are ever pending. */
        if (!(stepBusy && n64rt_rand_state != 0)) nuGfxFunc(0);
    }

    if ((statRetraces % 60) == 0) {
        plat_log("n64rt: retrace %u  gfx tasks %u  dl cmds %u  swaps %u  rom reads %u (%u KB)  shown %u",
                 (unsigned)statRetraces, (unsigned)statGfxTasks, (unsigned)statGfxCmds,
                 (unsigned)statSwaps, (unsigned)statRomReads, (unsigned)(statRomBytes >> 10),
                 plat_gfx_shown_count());
    }
}

/* ------------------------------------------------------------------ */
/* Graphics (stubbed)                                                   */
/* ------------------------------------------------------------------ */

void nuGfxThreadStart(void) {}
void nuGfxTaskMgrInit(void) {}
void nuGfxTaskAllEndWait(void) {}
void nuGfxDisplayOff(void) {}
void nuGfxDisplayOn(void) {}

void nuGfxFuncSet(NUGfxFunc func) { nuGfxFunc = func; }
void nuGfxSwapCfbFuncSet(NUGfxSwapCfbFunc func) { nuGfxSwapCfbFunc = func; }
void nuGfxPreNMIFuncSet(NUGfxPreNMIFunc func) { nuGfxPreNMIFunc = func; }

void nuGfxSetCfb(u16 **framebuf, u32 framebufnum) {
    nuGfxCfb = framebuf;
    nuGfxCfbNum = framebufnum;
    nuGfxCfb_ptr = framebuf[0];
}

void nuGfxSwapCfb(void *task) {
    (void)task;
    statSwaps++;
    n64rt_frames_shown++;
}

void nuGfxTaskStart(Gfx *gfxList_ptr, u32 gfxListSize, u32 ucode, u32 flag) {
    static NUScTask task;
    static u32 cfbIndex;

    (void)ucode;

    n64rt_gfx_run(gfxList_ptr);

    statGfxTasks++;
    statGfxCmds += gfxListSize / sizeof(Gfx);

    task.flags = flag;
    task.framebuffer = nuGfxCfb_ptr;

    if (flag & NU_SC_SWAPBUFFER) {
        if (nuGfxSwapCfbFunc != NULL) {
            nuGfxSwapCfbFunc((void *)&task);
        }
        n64rt_gfx_swap(1);
        if (nuGfxCfb != NULL && nuGfxCfbNum != 0) {
            cfbIndex = (cfbIndex + 1) % nuGfxCfbNum;
            nuGfxCfb_ptr = nuGfxCfb[cfbIndex];
        }
    }
}

/* ------------------------------------------------------------------ */
/* Video interface (no-ops)                                             */
/* ------------------------------------------------------------------ */

void osViSetMode(OSViMode *mode) { (void)mode; }
void osViSetSpecialFeatures(u32 func) { (void)func; }
void osViSetYScale(f32 scale) { (void)scale; }

/* ------------------------------------------------------------------ */
/* OS bits                                                              */
/* ------------------------------------------------------------------ */

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 count) {
    (void)mq;
    (void)msg;
    (void)count;
}

/* All I/O in this runtime completes synchronously, so there is never anything
   to wait for. */
s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flags) {
    (void)mq;
    (void)msg;
    (void)flags;
    return 0;
}

void osStopThread(OSThread *thread) { (void)thread; }
s32 __osSpSetPc(u32 pc) {
    (void)pc;
    return 0;
}
void osInvalDCache(void *addr, s32 size) {
    (void)addr;
    (void)size;
}
void osWritebackDCache(void *addr, s32 size) {
    (void)addr;
    (void)size;
}
u32 osVirtualToPhysical(void *addr) { return (u32)addr & 0x1FFFFFFF; }

void __assert(const char *exp, const char *filename, int line) {
    plat_fatal("n64rt: game assert at line %d (exp %p, file %p)", line, exp, filename);
}

/* ------------------------------------------------------------------ */
/* Cartridge ROM                                                        */
/* ------------------------------------------------------------------ */

void nuPiReadRom(u32 rom_addr, void *buf_ptr, u32 size) {
    statRomReads++;
    statRomBytes += size;

    if (rom_addr > plat_rom_size || size > plat_rom_size - rom_addr) {
        plat_fatal("n64rt: nuPiReadRom out of range: rom 0x%08x size 0x%x -> %p",
                   (unsigned)rom_addr, (unsigned)size, buf_ptr);
    }
    memcpy(buf_ptr, plat_rom + rom_addr, size);
}

/* The game's C library rand() (libkmc), not the Wii C library's: random
   events must follow the same sequence as on N64. The main loop calls it once
   per logic step, which test builds also use as a clock (see plat.h). */
int n64rt_rand_state;
int rand(void) {
    u32 v = (u32)n64rt_rand_state * 1103515245u;
    n64rt_rand_state = (int)(v + 12345u);
    return (int)(((s32)(v + 12346u)) >> 16) & 0x7FFF;
}
void srand(unsigned seed) { n64rt_rand_state = (int)seed; }

/* Quiet NaN returned by libultra's sinf/cosf for non-finite input
   (libm_vals.s on N64). */
const union {
    u32 i;
    float f;
} n64rt_qnan __asm__("__libm_qnan_f") = { 0x7F810000 };

/* ------------------------------------------------------------------ */
/* Cartridge SRAM (mirrored to a save file by the platform)             */
/* ------------------------------------------------------------------ */

#define SRAM_BYTES 0x8000
static u8 sramData[SRAM_BYTES];
static int sramLoaded;

s32 osEPiLinkHandle(OSPiHandle *handle) {
    (void)handle;
    return 0;
}

s32 osEPiStartDma(OSPiHandle *handle, OSIoMesg *mb, s32 direction) {
    /* devAddr may be given relative to the cart domain or as a full address. */
    u32 offset = (u32)mb->devAddr & 0x00FFFFFF;
    u32 size = mb->size;

    (void)handle;

    if (offset > SRAM_BYTES || size > SRAM_BYTES - offset) {
        plat_fatal("n64rt: SRAM access out of range: dev 0x%08x size 0x%x",
                   (unsigned)mb->devAddr, (unsigned)size);
    }
    if (!sramLoaded) {
        unsigned int got = plat_save_load(sramData, SRAM_BYTES);
        sramLoaded = 1;
        plat_log("n64rt: save file: %u bytes loaded", got);
    }
    if (direction == OS_READ) {
        memcpy(mb->dramAddr, sramData + offset, size);
    } else if (memcmp(sramData + offset, mb->dramAddr, size) != 0) {
        memcpy(sramData + offset, mb->dramAddr, size);
        plat_save_store(sramData, SRAM_BYTES, offset, size);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Controllers                                                          */
/* ------------------------------------------------------------------ */

static u16 prevButtons[NU_CONT_MAXCONTROLLERS];

u8 nuContInit(void) {
    PlatPad pads[NU_CONT_MAXCONTROLLERS];
    u8 pattern = 0;
    int i;

    plat_read_pads(pads);
    for (i = 0; i < NU_CONT_MAXCONTROLLERS; i++) {
        if (pads[i].connected) {
            nuContStatus[i].type = CONT_TYPE_NORMAL;
            nuContStatus[i].status = 0;
            nuContStatus[i].errno = 0;
            pattern |= 1 << i;
        } else {
            nuContStatus[i].type = 0;
            nuContStatus[i].status = 0;
            nuContStatus[i].errno = CONT_NO_RESPONSE_ERROR;
        }
    }
    plat_log("n64rt: nuContInit -> controller pattern 0x%x", pattern);
    return pattern;
}

void nuContDataGetExAll(NUContData *contdata) {
    PlatPad pads[NU_CONT_MAXCONTROLLERS];
    int i;

    plat_read_pads(pads);
    for (i = 0; i < NU_CONT_MAXCONTROLLERS; i++) {
        if (pads[i].connected) {
            contdata[i].button = pads[i].buttons;
            contdata[i].stick_x = pads[i].stick_x;
            contdata[i].stick_y = pads[i].stick_y;
            contdata[i].errno = 0;
            contdata[i].trigger = pads[i].buttons & ~prevButtons[i];
            prevButtons[i] = pads[i].buttons;
        } else {
            contdata[i].button = 0;
            contdata[i].stick_x = 0;
            contdata[i].stick_y = 0;
            contdata[i].errno = CONT_NO_RESPONSE_ERROR;
            contdata[i].trigger = 0;
            prevButtons[i] = 0;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Controller Pak (reported as not inserted)                            */
/* ------------------------------------------------------------------ */

void nuContPakOpen(NUContPakFile *file, u32 contNo) {
    (void)contNo;
    file->type = NU_CONT_PAK_TYPE_NONE;
    file->error = PFS_ERR_NOPACK;
}
s32 nuContPakGetFree(NUContPakFile *file) {
    file->error = PFS_ERR_NOPACK;
    return 0;
}
void nuContPakCodeSet(u8 *companyCode, u8 *gameCode) {
    (void)companyCode;
    (void)gameCode;
}
void nuContPakRepairId(NUContPakFile *file) { file->error = PFS_ERR_NOPACK; }
void nuContPakFileOpenJis(NUContPakFile *file, u8 *noteName, u8 *extName, u32 mode, s32 size) {
    (void)noteName;
    (void)extName;
    (void)mode;
    (void)size;
    file->error = PFS_ERR_NOPACK;
}
void nuContPakFileReadWrite(NUContPakFile *file, s32 offset, s32 size, u8 *buf, u32 mode) {
    (void)offset;
    (void)size;
    (void)buf;
    (void)mode;
    file->error = PFS_ERR_NOPACK;
}
void nuContPakFileDeleteJis(NUContPakFile *file, u8 *noteName, u8 *extName) {
    (void)noteName;
    (void)extName;
    file->error = PFS_ERR_NOPACK;
}
void nuContPakFileNum(NUContPakFile *file, s32 *max_files, s32 *used_files) {
    file->error = PFS_ERR_NOPACK;
    *max_files = 0;
    *used_files = 0;
}

