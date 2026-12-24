/* Perfect Dark: what the Wii build supplies in place of N64-only code. */
#include <ultra64.h>
#include "types.h"
#include <stdarg.h>
#include <PR/os_gbpak.h>
#include <PR/os_motor.h>
#include "plat.h"

/* Microcode: the runtime translates the display and audio lists itself, so
   these only need to exist (the game passes their addresses in its tasks).
   n64rt_f3dpd_text is the same address as gspTextStart and tells the runtime
   that graphics tasks use Perfect Dark's command format (F3DPD). */
long long int rspbootTextStart[1], rspbootTextEnd[1];
u64 aspTextStart[1], aspDataStart[1];
u64 gspTextStart[1], gspDataStart[1];
extern u64 n64rt_f3dpd_text[1] __attribute__((alias("gspTextStart")));


/* No Transfer Pak, Rumble Pak or Controller Pak yet. */
s32 osGbpakInit(OSMesgQueue *mq, OSPfs *pfs, int channel) {
    (void) mq;
    (void) pfs;
    (void) channel;
    return PFS_ERR_NOPACK;
}
s32 osGbpakPower(OSPfs *pfs, s32 flag) {
    (void) pfs;
    (void) flag;
    return PFS_ERR_NOPACK;
}
s32 osGbpakReadWrite(OSPfs *pfs, u16 flag, u16 address, u8 *buffer, u16 size) {
    (void) pfs;
    (void) flag;
    (void) address;
    (void) buffer;
    (void) size;
    return PFS_ERR_NOPACK;
}
s32 osGbpakReadId(OSPfs *pfs, OSGbpakId *id, u8 *status) {
    (void) pfs;
    (void) id;
    (void) status;
    return PFS_ERR_NOPACK;
}
/* osMotorProbe: the runtime's (the Rumble Pak). */
s32 osPfsChecker(OSPfs *pfs) {
    (void) pfs;
    return PFS_ERR_NOPACK;
}
s32 osPfsReSizeFile(OSPfs *pfs, u16 company, u32 game, u8 *name, u8 *ext, int length) {
    (void) pfs;
    (void) company;
    (void) game;
    (void) name;
    (void) ext;
    (void) length;
    return PFS_ERR_NOPACK;
}

/* The RDP's status registers: used by the game's profiler and crash screen. */
u32 osDpGetStatus(void) {
    return 0;
}
void osDpSetStatus(u32 status) {
    (void) status;
}
void osDpGetCounters(u32 *counters) {
    counters[0] = counters[1] = counters[2] = counters[3] = 0;
}

/* The video interface's horizontal scale: the runtime scales the frame
   itself. */
void osViSetXScale(f32 scale) {
    (void) scale;
}

/* The crash screen's thread list. */
OSThread *__osGetCurrFaultedThread(void) {
    return NULL;
}

/* The game's debug output (rmon.c), off. */
int _Printf(void *prout, char *arg, const char *fmt, va_list args) {
    (void) prout;
    (void) arg;
    (void) fmt;
    (void) args;
    return 0;
}

/* For the runtime's hang report: the scheduler's state. */
#include <PR/sched.h>
extern OSSched g_Sched;
extern u32 g_MainNumGfxTasks;
extern s32 g_MainChangeToStageNum;
void n64rt_game_report(void) {
    plat_report("  PD scheduler: RSP task %p, RDP task %p, gfx list %p, audio list %p, doAudio %d, frames %u",
                (void *) g_Sched.curRSPTask, (void *) g_Sched.curRDPTask, (void *) g_Sched.gfxListHead,
                (void *) g_Sched.audioListHead, (int) g_Sched.doAudio, (unsigned) g_Sched.frameCount);
    plat_report("  PD main: gfx tasks outstanding %u, changing to stage %d", (unsigned) g_MainNumGfxTasks,
                (int) g_MainChangeToStageNum);
    {
        extern OSMesgQueue g_PiMesgQueue, g_JoyStopCyclicPollingMesgQueue, g_JoyStopCyclicPollingDoneMesgQueue;
        extern bool g_JoyBusy, g_JoyInitDone;
        extern s32 g_JoyCyclicPollDisableCount;
        extern u32 var8005ee68;
        plat_report("  PD joy: busy %d, init %d, disable count %d, ee68 %u, SI queue %d, stop %d, stop-done %d",
                    (int) g_JoyBusy, (int) g_JoyInitDone, (int) g_JoyCyclicPollDisableCount, (unsigned) var8005ee68,
                    (int) g_PiMesgQueue.validCount, (int) g_JoyStopCyclicPollingMesgQueue.validCount,
                    (int) g_JoyStopCyclicPollingDoneMesgQueue.validCount);
    }
}

/* MP3 (speech, some music). On the N64 the CPU decodes the bitstream
   (lib/mp3) and the audio microcode finishes each frame (command 0x07, with
   0x08 setting an address before it). Here command 0x07 decodes the next
   frame of the current file with minimp3 (public domain) straight from the
   ROM, as the Perfect Dark PC port does; 0x08 has nothing left to do. */
/* The game's decoder has functions of the same names. */
#define mp3dec_init mm3_dec_init
#define mp3dec_decode_frame mm3_dec_decode_frame
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#include "minimp3.h"
#include <string.h>

extern struct mp3vars g_Mp3Vars;
extern s32 g_Mp3WiiRestart;

int n64rt_audio_game_command(unsigned int w0, unsigned int w1, unsigned char *dmem) {
    static mp3dec_t dec;
    static u32 offset;
    unsigned int op = w0 >> 24;
    (void) dmem;
    if (op == 0x08) return 1;
    if (op != 0x07) return 0;
    {
        s16 *out = (s16 *) (w1 | 0x80000000u);
        u32 size = (u32) g_Mp3Vars.filesize;
        u32 rom = (u32) g_Mp3Vars.romaddr & 0x0FFFFFFF;
        int samples = 0;
        if (g_Mp3WiiRestart) {
            g_Mp3WiiRestart = 0;
            mp3dec_init(&dec);
            offset = 0;
        }
        if (rom + size <= plat_rom_size && offset < size) {
            mp3dec_frame_info_t info;
            samples = mp3dec_decode_frame(&dec, plat_rom + rom + offset, (int) (size - offset), out, &info);
            if (info.frame_bytes == 0) offset = size; /* nothing more to decode */
            offset += info.frame_bytes;
            if (samples > 580) samples = 580;
        }
        if (samples < 580) memset(out + samples, 0, (580 - samples) * sizeof(s16));
    }
    return 1;
}

/* Light glare. For each light on screen the game notes the depth the light
   should have and where it is in the N64 depth buffer; when the frame has
   been drawn it reads the buffer there, and draws the glare only if nothing
   nearer covers the light (sched.c, artifact.c). The runtime draws with the
   Wii's GPU and keeps no N64 depth buffer, so for now every light is taken
   as uncovered: its expected depth is written where the game will read it.
   TODO: read the GPU's depth at those points. */
#ifndef MAX_ARTIFACTS
#define MAX_ARTIFACTS 120
#endif
extern struct artifact *sched_get_pending_artifacts(void);
extern u8 g_SchedArtifactsWithDualBuffers[3];
extern s32 g_SchedPendingArtifactsIndex;

extern u16 *g_ZbufPtr1;
extern u16 artifacts_calculate_unk04(f32 arg0);
extern s16 vi_get_width(void);
extern s16 vi_get_height(void);

/* Light glare and the sun's lens flare: the game reads the N64 depth buffer
   at each light's pixel after the frame is drawn (the scheduler's
   "artifacts") and compares it with the light's own depth. The runtime
   draws depth on the GPU, so it is read there when the task ends (the GPU
   still holds the frame: it is copied out at the next swap) and written to
   those pixels in the N64's own depth encoding.
   GX depth d (gfx_gx.c, perspective): d = (1 + z) / 4 for the N64's
   normalised z, so the N64 screen depth (viewport 511, 15.3 fixed point,
   as artifact.c computes it) is 4 * d * 511 * 32; 0xfffc is the cleared
   buffer (nothing drawn there, past the far plane). */
/* Test builds only (plat_test_pause_us exists there): whether the game writes into the graphics memory of a frame
   while that frame is drawn. The game builds a frame while the last one is
   drawn, alternating two buffers (gfxmemory.c); the N64 drew in no time, the
   Wii takes far longer, and if the game gets two frames ahead it overwrites
   the matrices and vertices being drawn. Suspected for Joanna's triangles
   flying across the screen on the Wii only (2026-12-10). Logged, first 30. */
#include "bss.h"
#include "constants.h"
extern u8 *g_GfxBuffers[];
extern u8 *g_VtxBuffers[];
extern u8 g_GfxActiveBufferIndex;
extern s32 g_GfxNumSwaps;
extern u32 g_VtxSizesByPlayerCount[];
extern u32 g_GfxSizesByPlayerCount[];
extern void plat_log(const char *fmt, ...);
extern unsigned int plat_test_pause_us __attribute__((weak));
static s32 raceBuf = -1, raceSwaps;
static u32 raceVtxHash, raceGfxHash, raceVtxSize, raceGfxSize;

static u32 race_hash(const u8 *p, u32 n) {
    const u32 *w = (const u32 *)p;
    u32 h = 2166136261u, i;
    for (i = 0; i < n / 4; i++) h = (h ^ w[i]) * 16777619u;
    return h;
}

void n64rt_gfx_task_start(OSTask *task) {
    u8 *dl = (u8 *)task->t.data_ptr;
    s32 i, pc = PLAYERCOUNT();
    raceBuf = -1;
    if (&plat_test_pause_us == NULL) return; /* a release build */
    if (pc < 1 || pc > 4 || g_GfxBuffers[0] == NULL) return;
    raceGfxSize = g_GfxSizesByPlayerCount[pc - 1];
    raceVtxSize = g_VtxSizesByPlayerCount[pc - 1];
    for (i = 0; i < 2; i++) {
        if (dl >= g_GfxBuffers[i] && dl < g_GfxBuffers[i] + raceGfxSize) raceBuf = i;
    }
    if (raceBuf < 0) return;
    raceSwaps = g_GfxNumSwaps;
    raceVtxHash = race_hash(g_VtxBuffers[raceBuf], raceVtxSize);
    raceGfxHash = race_hash(g_GfxBuffers[raceBuf], raceGfxSize);
}

static void race_check(void) {
    static int told;
    u32 v, gfx;
    if (raceBuf < 0) return;
    v = race_hash(g_VtxBuffers[raceBuf], raceVtxSize);
    gfx = race_hash(g_GfxBuffers[raceBuf], raceGfxSize);
    if ((v != raceVtxHash || gfx != raceGfxHash) && told < 30) {
        told++;
        plat_log("pd: graphics memory of a frame changed while it was drawn: buffer %d, %s%s, game %d swaps on, "
                 "now building into buffer %d",
                 raceBuf, v != raceVtxHash ? "matrices/vertices " : "", gfx != raceGfxHash ? "display list" : "",
                 g_GfxNumSwaps - raceSwaps, g_GfxActiveBufferIndex);
    }
    raceBuf = -1;
}

/* Lights read before the depth was cleared for the gun, this task. */
static u8 lightRead[MAX_ARTIFACTS];

/* The depths of the lights in a rectangle of the screen. */
static void read_lights(s32 ulx, s32 uly, s32 lrx, s32 lry) {
    struct artifact *a = sched_get_pending_artifacts();
    s32 w = vi_get_width(), h = vi_get_height(), i;
    if (g_ZbufPtr1 == NULL || w <= 0 || h <= 0) return;
    for (i = 0; i < MAX_ARTIFACTS; i++) {
        s32 idx, x, y;
        f32 d;
        u16 v;
        if (lightRead[i] || a[i].type == ARTIFACTTYPE_FREE || a[i].zbufptr == NULL) continue;
        idx = a[i].zbufptr - g_ZbufPtr1;
        if (idx < 0 || idx >= w * h) continue;
        x = idx % w;
        y = idx / w;
        if (x < ulx || x >= lrx || y < uly || y >= lry) continue;
        lightRead[i] = 1;
        d = plat_gfx_peek_depth(x, y);
        v = d >= 0.5f ? 0xfffc : (artifacts_calculate_unk04(d * 4.0f * 511.0f * 32.0f) & 0xfffc);
        *a[i].zbufptr = v;
        if (g_SchedArtifactsWithDualBuffers[g_SchedPendingArtifactsIndex] && a[i].depthptr != NULL)
            *a[i].depthptr = v;
    }
}

/* gfx_f3dex2.c: the game clears this part of the depth in mid-frame. */
void n64rt_gfx_depth_clearing(int ulx, int uly, int lrx, int lry) { read_lights(ulx, uly, lrx, lry); }

void n64rt_gfx_task_done(void) {
    race_check();
    read_lights(0, 0, 0x7FFF, 0x7FFF);
    bzero(lightRead, sizeof(lightRead));
}
