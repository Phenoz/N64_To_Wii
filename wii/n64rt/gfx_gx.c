/*
 * GX backend for the n64rt graphics interface (see plat.h).
 *
 * Receives software-transformed clip-space triangles and draws them with the
 * Wii's GX, translating the N64 colour combiner into TEV stages.
 */
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <malloc.h>
#include <ogc/machine/processor.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

#include "plat.h"

/* from plat_wii.c */
extern GXRModeObj *wii_rmode;      /* the TV's mode now (the settings menu changes it) */
extern GXRModeObj *wii_rmode_full; /* the console's own: no other has more lines */
extern void *wii_xfb[3];
extern void OSReport(const char *fmt, ...);

/* The N64 frame's size (plat_gfx_set_screen). */
static float N64_W = 320.0f, N64_H = 240.0f;
#define FIFO_SIZE (256 * 1024)
/* A mipmapped texture takes a slot for each of its levels and one for the
   whole. One game's level has over 1024 in one frame: with
   that many slots the last ones drawn, the digits and the muzzle flashes,
   came out as white squares. */
#define MAX_TEXTURES 4096

typedef struct {
    GXTexObj obj;
    void *data;
    unsigned int gen; /* tells a slot's textures apart over time */
    unsigned int bytes; /* counted in texBytes */
} TexSlot;

static TexSlot textures[MAX_TEXTURES];
static unsigned int texGen;
static int firstFree = 1; /* no slot below it is free */
/* Textures' memory, and how much of it before the caller is told there is no
   room (it then drops those the current frame has not used). */
static unsigned int texBytes;
#define TEX_BYTES_MAX (16 * 1024 * 1024)

/* A free slot, or 0. The caller fills in its data at once. */
static int free_slot(void) {
    while (firstFree < MAX_TEXTURES && textures[firstFree].data != NULL) firstFree++;
    return firstFree < MAX_TEXTURES ? firstFree : 0;
}

/* Mipmapped textures (plat_gfx_tex_mip): their levels, to find them again
   and to drop them with any level. */
#define MAX_MIPS 256
typedef struct {
    unsigned int id; /* 0 = unused */
    int n; /* ids kept: the levels, and the grain's last */
    unsigned int ids[9], gens[9];
    int grained;
    PlatGrain grain;
} MipEntry;
static MipEntry mips[MAX_MIPS];

#ifdef N64RT_HEAPCHECK
/* Debug (N64RT_HEAPCHECK): walk newlib's heap chunks (size word at +4, low
   bits flags) from the first to the top chunk and log the first bad one
   with what ran before. Called at each frame's end; a temporary call after
   each game task (Goemon: tskSendMsg in tmanager.c) names the task that
   wrote into the heap. Expect one report where the heap moves from MEM1
   to MEM2 (a fence chunk), at frame 0. */
extern char *__malloc_sbrk_base;
extern char *__malloc_av_[];
void plat_heap_check(const char *where, unsigned int a, unsigned int b) {
    extern unsigned int plat_test_frame(void);
    static int reported, walks;
    static char *lastBad;
    char *top = __malloc_av_[2], *p = (char *)(((unsigned int)__malloc_sbrk_base + 7) & ~7u), *prev = NULL;
    unsigned int n = 0;
    if (reported >= 4 || __malloc_sbrk_base == NULL || __malloc_sbrk_base == (char *)-1) return;
    while (p != top && n < 100000) {
        unsigned int sz = *(unsigned int *)(p + 4) & ~7u;
        if (sz < 16 || sz > 0x2000000u || p + sz > top) {
            if (p == lastBad) return;
            lastBad = p;
            plat_log("HEAPCHECK frame %u after %s %08x %08x: chunk %p size word %08x (previous %p, top %p, %u chunks); words %08x %08x %08x %08x",
                     plat_test_frame(), where ? where : "?", a, b, p, *(unsigned int *)(p + 4), prev, top, n,
                     ((unsigned int *)p)[0], ((unsigned int *)p)[1], ((unsigned int *)p)[2], ((unsigned int *)p)[3]);
            reported++;
            return;
        }
        prev = p;
        p += sz;
        n++;
    }
    if (walks++ == 0) plat_log("HEAPCHECK first walk: %u chunks to top %p", n, top);
}
#endif

static float scaleX, scaleY, offX, offY;
extern int wii_pillarbox;
static unsigned int frameCount;

/* Frames at which a test build dumps its own framebuffer to the debug log, so
   a headless run can be checked. Enabled with -DN64RT_SCREENSHOTS. */
#ifdef N64RT_SCREENSHOTS
#endif

/* (Re)apply everything that depends on the video mode or the aspect setting.
   Called at start-up and whenever the settings menu changes either. */
/* The video mode changed (the settings menu, on the main thread): applied
   by the drawing thread at the end of its next frame, as GPU commands sent
   from another thread can land in the middle of a triangle. */
static volatile int modePending;
void plat_gfx_mode_changed(void) { modePending = 1; }
/* The mode the GPU is set up for: wii_rmode as of the last apply_mode. The
   frame being drawn while the menu changes the mode is finished in this one.
   With the sizes of both mixed, going from "240p, sharp" to 480i or back sent
   that frame through the smooth 240p's texture, which is not there: a copy
   to address 0, over the Wii's own data and the game's. */
static GXRModeObj *gfxMode;

/* libogc pauses one thread, "the GX thread", when the GPU's command queue
   fills up (the GPU behind by FIFO_SIZE), and lets it go on when the GPU has
   caught up. It was the thread that started graphics, but the games draw
   from their own threads: the wrong thread was paused, and the one drawing
   wrote on over commands the GPU had not read yet. On the Wii only (Dolphin's
   GPU never falls that far behind): parts of a picture missing (Tony Hawk's
   floor and skater), huge stray triangles (Perfect Dark), GPU lock-ups.
   Every entry point that sends GPU commands makes its thread the GX thread
   first. A thread paused by a full queue stays paused if another takes over
   (libogc lets only the GX thread go), so that wait comes first. */
static lwp_t gxWriter = LWP_THREAD_NULL;
static unsigned int gxWriterWaits;
static void gx_writer(void) {
    lwp_t self = LWP_GetSelf(), old;
    int us;
    if (self == gxWriter) return;
    old = GX_GetCurrentGXThread();
    for (us = 0; old != self && old != LWP_THREAD_NULL && LWP_ThreadIsSuspended(old) && us < 50000; us += 100) {
        if (us == 0) gxWriterWaits++;
        usleep(100);
    }
    GX_SetCurrentGXThread();
    gxWriter = self;
}

/* 240p, smooth: the picture is drawn with twice the lines and each pair
   blended into one as it is copied out (squeeze_picture). With 240 lines
   drawn and no smoothing (the N64 smooths its edges) small bright things
   jumped from line to line as they moved: Snowboard Kids 2's lamps in the
   first course's tunnel, seen on a CRT as flicker. "240p-sharp" draws the 240
   lines as they are; so does a game with no memory for the bigger picture. */
extern int plat_smooth_240p(void); /* plat_wii.c */
static int drawnH;                 /* lines drawn: the mode's, or twice that */
static unsigned int smoothTex;     /* the big picture, and its lines */
static int smoothTexH;

static int smooth_tex(int w, int h) {
    unsigned int size = GX_GetTexBufferSize((u16)w, (u16)h, GX_TF_RGBA8, GX_FALSE, 0);
    int id;
    if (smoothTex != 0 && smoothTexH == h) return 1;
    if (smoothTex != 0) plat_gfx_tex_destroy(smoothTex);
    smoothTex = 0;
    id = free_slot();
    if (id == 0) return 0;
    textures[id].data = memalign(32, size);
    if (textures[id].data == NULL) {
        plat_log("n64rt gfx: no memory for the smooth 240p picture (%u KB): drawn sharp", size / 1024);
        return 0;
    }
    DCFlushRange(textures[id].data, size);
    textures[id].gen = ++texGen;
    GX_InitTexObj(&textures[id].obj, textures[id].data, (u16)w, (u16)h, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    smoothTex = (unsigned int)id;
    smoothTexH = h;
    return 1;
}

/* The projection the GPU has (load_projection), and the viewport: its place,
   and the screen depths of the near and far planes. */
static struct {
    int known, ortho, z_decal, z_fixed, at_near;
    float z_at, a, b;
} projSet;
static float vpNow[4], vpNear, vpFar;
static void depth_range(float near, float far) {
    vpNear = near;
    vpFar = far;
    GX_SetViewport(vpNow[0], vpNow[1], vpNow[2], vpNow[3], near, far);
}
static void set_viewport(float x, float y, float w, float h) {
    vpNow[0] = x;
    vpNow[1] = y;
    vpNow[2] = w;
    vpNow[3] = h;
    depth_range(0.0f, 1.0f);
    projSet.known = 0; /* it may want another range */
}

static void apply_mode(void) {
    gx_writer();
    GXRModeObj *rm = gfxMode = wii_rmode;
    f32 yscale;
    u32 xfbHeight;

    drawnH = rm->efbHeight;
    if (rm->efbHeight <= 264 && plat_smooth_240p() && smooth_tex(rm->fbWidth, 2 * rm->efbHeight))
        drawnH = 2 * rm->efbHeight;
    set_viewport(0, 0, rm->fbWidth, drawnH);
    yscale = GX_GetYScaleFactor(rm->efbHeight, rm->xfbHeight);
    xfbHeight = GX_SetDispCopyYScale(yscale);
    GX_SetScissor(0, 0, rm->fbWidth, drawnH);
    GX_SetDispCopySrc(0, 0, rm->fbWidth, rm->efbHeight);
    GX_SetDispCopyDst(rm->fbWidth, xfbHeight);
    GX_SetCopyFilter(rm->aa, rm->sample_pattern, GX_TRUE, rm->vfilter);
    GX_SetFieldMode(rm->field_rendering, ((rm->viHeight == 2 * rm->xfbHeight) ? GX_ENABLE : GX_DISABLE));

    /* Fill the frame, except: in a 240-line mode keep one N64 line per
       scanline (centred if the mode has spare lines, as PAL does), and on a
       16:9 TV use the middle three quarters so the picture stays 4:3. A frame
       of more lines than that (512 x 384, say) is
       stretched over the whole height, as the VI does. */
    scaleX = (float)rm->fbWidth / N64_W;
    scaleY = rm->efbHeight < 2 * N64_H && N64_H <= 240.0f ? 1.0f : (float)rm->efbHeight / N64_H;
    if (drawnH != rm->efbHeight) scaleY *= 2.0f;
    if (wii_pillarbox) scaleX *= 0.75f;
    offX = (rm->fbWidth - N64_W * scaleX) * 0.5f;
    offY = (drawnH - N64_H * scaleY) * 0.5f;
}

void plat_gfx_set_screen(int w, int h) {
    gx_writer();
    N64_W = (float)w;
    N64_H = (float)h;
    apply_mode(); /* from the drawing thread (gfx_f3dex2.c) */
}

/* ------------------------------------------------------------------ */
/* GPU watchdog                                                         */
/* ------------------------------------------------------------------ */

/* Waiting for the GPU with GX_DrawDone() blocks forever if it has locked up,
   which freezes the picture and the game (music, on its own interrupt, keeps
   playing). Wait with a time limit instead; on a lock-up, write what was drawn
   last to the log, reset the GPU and carry on. */
static volatile int gpuDone;
volatile int plat_gfx_busy; /* plat.h */
static void *gxFifo;
static void gx_setup(void);
static unsigned int gpuHangs;

typedef struct {
    unsigned int frame, tex, combineHi, combineLo, n, texW, texH;
    unsigned char ortho, blend, alphaTest, zTest, wrapS, wrapT, twoCycle;
    /* For finding the draw the GPU stopped in: where this draw's commands
       end in the FIFO (the CPU's write pointer after it), and more of its
       state. */
    unsigned int fifoEnd, tex1, tex1W, tex1H, texAddr;
    unsigned char fog, zmark, linear, wrap1S, wrap1T, filled;
} DrawNote;
#define DRAW_NOTES 256
static DrawNote drawNotes[DRAW_NOTES];
static unsigned int drawNoteNext;
static DrawNote *lastNote;

/* The CPU's FIFO write pointer (the processor interface's register, to a
   32-byte burst): where the next command goes. Read directly, as
   GX_GetCPUFifo flushes the write-gather pipe, which after every draw would
   cost time and change what the GPU sees. */
static unsigned int fifo_write_pos(void) { return *(volatile unsigned int *)0xCC003014 & 0x1FFFFFE0; }

static void gpu_done_cb(void) { gpuDone = 1; }

/* Draws and copies sent to the GPU, and how many had been when it was last
   seen idle (gpu_wait): reading its frame or depth buffer from the CPU while
   it still draws into it corrupts the GPU on a real Wii (stray huge
   triangles, then a lock-up; Dolphin does not mind). */
static unsigned int gpuSent, gpuSentIdle = ~0u;

static unsigned int hangsInARow, lastHangFrame;

/* The CPU's FIFO write position (physical) at the last wait the GPU
   finished: the command stream from there on is what a lock-up report
   checks (fifo_check). Each wait flushes the write-gather pipe there, so a
   command starts at it (after up to 31 bytes of NOPs). */
static unsigned int fifoGood;

/* Parses the commands in the FIFO from `from` to `to` (physical) as the GPU
   does, reading memory past the CPU's cache, as the GPU sees it: a byte that
   starts no command means the stream was damaged after it was written.
   Draws are the runtime's own (format 0: position 3 floats, colour 4 bytes,
   texture coordinates 2 floats). */
static void fifo_check(unsigned int from, unsigned int to, unsigned int rd) {
    const unsigned char *u = (const unsigned char *)MEM_K0_TO_K1(gxFifo);
    unsigned int base = MEM_VIRTUAL_TO_PHYSICAL(gxFifo);
    unsigned int off = (from - base) % FIFO_SIZE, len = (to - from + FIFO_SIZE) % FIFO_SIZE;
    unsigned int rdOff = (rd - from + FIFO_SIZE) % FIFO_SIZE, at = 0, cmds = 0, draws = 0, rdOp = 0, rdAt = 0;
    int rdSeen = 0;
#define FB(k) u[(off + (k)) % FIFO_SIZE]
    while (at < len) {
        unsigned int op = FB(at), n;
        if (op == 0x00 || op == 0x48) n = 1;                     /* NOP, invalidate vertex cache */
        else if (op == 0x08) n = 6;                               /* CP register */
        else if (op == 0x61) n = 5;                               /* BP register */
        else if (op == 0x10) n = 5 + 4 * (((FB(at + 1) << 8) | FB(at + 2)) + 1); /* XF registers */
        else if (op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38) n = 5; /* indexed XF loads */
        else if (op == 0x40) n = 9;                               /* call display list */
        else if (op >= 0x80 && op <= 0xBF && (op & 7) == 0) {     /* draw, vertex format 0 */
            n = 3 + 24 * ((FB(at + 1) << 8) | FB(at + 2));
            draws++;
        } else {
            unsigned int k, b = at >= 16 ? at - 16 : 0;
            char hex[3 * 48 + 1];
            for (k = 0; k < 48; k++) snprintf(hex + 3 * k, 4, " %02x", FB(b + k));
            plat_report("  FIFO check: no command at +%u (byte %02x, address %08x), after %u commands (%u draws) "
                        "from %08x; the GPU reads at +%u. Bytes from +%u:%s",
                        at, op, base + (off + at) % FIFO_SIZE, cmds, draws, from, rdOff, b, hex);
            return;
        }
        if (!rdSeen && rdOff >= at && rdOff < at + n) {
            rdSeen = 1;
            rdOp = op;
            rdAt = at;
        }
        at += n;
        cmds++;
    }
#undef FB
    plat_report("  FIFO check: %u bytes from %08x parse as %u commands (%u draws); the GPU reads at +%u%s, in a "
                "command %02x at +%u", len, from, cmds, draws, rdOff, rdSeen ? "" : " (outside them)", rdOp, rdAt);
}

static void report_gpu_hang(const char *where) {
    unsigned int i, live = 0;
    u8 overhi, underlo, readIdle, cmdIdle, brkpt;
    GXFifoObj gp;
    void *rd, *wt;
    struct mallinfo mi = mallinfo();

    gpuHangs++;
    GX_GetGPStatus(&overhi, &underlo, &readIdle, &cmdIdle, &brkpt);
    GX_GetGPFifo(&gp);
    GX_GetFifoPtrs(&gp, &rd, &wt);
    for (i = 1; i < MAX_TEXTURES; i++)
        if (textures[i].data) live++;
    plat_report("GPU did not finish (%s) at frame %u, lock-up #%u.", where, frameCount, gpuHangs);
    plat_report("  GP status: overflow %u underflow %u read-idle %u command-idle %u breakpoint %u", overhi, underlo,
                readIdle, cmdIdle, brkpt);
    plat_report("  FIFO: base %p read %p write %p count %u wrap %u overflows %u", gxFifo, rd, wt,
                GX_GetFifoCount(&gp), GX_GetFifoWrap(&gp), GX_GetOverflowCount());
    plat_report("  textures live %u; heap in use %u, free %u; arena1 %p-%p arena2 %p-%p", live, mi.uordblks,
                mi.fordblks, SYS_GetArena1Lo(), SYS_GetArena1Hi(), SYS_GetArena2Lo(), SYS_GetArena2Hi());
    if (gpuHangs > 3) return; /* the draw list only once or twice */
    fifo_check(fifoGood, fifo_write_pos(), (unsigned int)rd & 0x1FFFFFFF);
    {
        /* The draw whose commands hold the GPU's read pointer: the one it
           stopped in (to a FIFO burst, 32 bytes). */
        unsigned int r = (unsigned int)rd & 0x1FFFFFFF, prev = 0, j;
        for (j = 0; j < DRAW_NOTES; j++) {
            const DrawNote *d = &drawNotes[(drawNoteNext + j) % DRAW_NOTES];
            unsigned int end = d->fifoEnd & 0x1FFFFFFF;
            if (!d->filled) continue;
            if (prev != 0 && prev <= r && r < end + 32) {
                plat_report("  The GPU stopped in this draw (FIFO %08x-%08x, read %08x):", prev, end, r);
                plat_report("    frame %u: %u verts, tex %u %ux%u at %08x wrap %u/%u %s, tex1 %u %ux%u wrap %u/%u, "
                            "cc %06x %08x 2cyc %u, fog %u zmark %u, ortho %u blend %u atest %u ztest %u",
                            d->frame, d->n, d->tex, d->texW, d->texH, d->texAddr, d->wrapS, d->wrapT,
                            d->linear ? "linear" : "near", d->tex1, d->tex1W, d->tex1H, d->wrap1S, d->wrap1T,
                            d->combineHi, d->combineLo, d->twoCycle, d->fog, d->zmark, d->ortho, d->blend,
                            d->alphaTest, d->zTest);
            }
            prev = end;
        }
    }
    plat_report("  Last draws, oldest first:");
    for (i = DRAW_NOTES - 16; i < DRAW_NOTES; i++) {
        const DrawNote *d = &drawNotes[(drawNoteNext + i) % DRAW_NOTES];
        if (d->n == 0) continue;
        plat_report("  frame %u: %u verts, tex %u (%ux%u wrap %u/%u), cc %06x %08x 2cyc %u, ortho %u blend %u "
                    "atest %u ztest %u",
                    d->frame, d->n, d->tex, d->texW, d->texH, d->wrapS, d->wrapT, d->combineHi, d->combineLo,
                    d->twoCycle, d->ortho, d->blend, d->alphaTest, d->zTest);
    }
}

static void forget_sent(void);

/* Returns 1 if the GPU finished, 0 if it had to be reset. */
/* Nonzero while a thread waits for the GPU: a test's fast-forward does not
   take that for the game being idle (plat_wii.c). */
volatile int plat_gpu_waiting;
static int gpu_wait(const char *where) {
    gx_writer();
    int us;
    unsigned int mark;
    gpuDone = 0;
    GX_SetDrawDone();
    mark = fifo_write_pos();
    plat_gpu_waiting++;
    for (us = 0; us < 1000000 && !gpuDone; us += 250) usleep(250);
    plat_gpu_waiting--;
#ifdef N64RT_FAKE_GPU_HANG
    /* Debug: act as if the GPU locked up at this frame, to test recovery. */
    {
        static int faked;
        if (!faked && frameCount >= N64RT_FAKE_GPU_HANG) {
            faked = 1;
            usleep(1000000); /* a real lock-up waits out the timeout first */
            gpuDone = 0;
        }
    }
#endif
    if (gpuDone) {
        gpuSentIdle = gpuSent;
        fifoGood = mark;
        return 1;
    }
    report_gpu_hang(where);
    hangsInARow = (lastHangFrame + 1 >= frameCount) ? hangsInARow + 1 : 1;
    lastHangFrame = frameCount;
    if (hangsInARow >= 5) {
        plat_fatal("The graphics chip stopped responding (%u times in a row).\n\n"
                   "A report was written to n64rt-log.txt next to the ROM.\n"
                   "Please send it (or a photo of this screen) to the developer.",
                   hangsInARow);
    }
    /* Reset the GPU and set it up again from scratch; the next draw sends
       all of its state again. */
    GX_AbortFrame();
    gx_setup();
    forget_sent();
    return 0;
}

unsigned int plat_gfx_hang_count(void) { return gpuHangs; }

void plat_gfx_read_back(unsigned short *dst, int w, int h, int stride) {
    gx_writer();
    int x, y;
    gpu_wait("read back");
    for (y = 0; y < h; y++) {
        int ey = (int)(offY + (y + 0.5f) * scaleY);
        for (x = 0; x < w; x++) {
            GXColor c;
            GX_PeekARGB((u16)(int)(offX + (x + 0.5f) * scaleX), (u16)ey, &c);
            dst[y * stride + x] = (unsigned short)(((c.r >> 3) << 11) | ((c.g >> 3) << 6) | ((c.b >> 3) << 1) | 1);
        }
    }
    DCFlushRange(dst, (unsigned int)(h * stride * 2));
}

/* The depth of the drawn frame at an N64 pixel, 0 (near) to 1 (far, or
   nothing drawn), for games that read the N64 depth buffer back. Valid
   after a display task and before plat_gfx_end_frame (which clears it).
   Waits for the GPU if anything was drawn since it was last idle: once a
   frame was not enough, as a second task in the same frame (Perfect Dark)
   was still being drawn while its lights' depths were read. */
float plat_gfx_peek_depth(int x, int y) {
    gx_writer();
    u32 z = 0;
    if (gpuSent != gpuSentIdle) gpu_wait("depth read");
    GX_PeekZ((u16)(int)(offX + (x + 0.5f) * scaleX), (u16)(int)(offY + (y + 0.5f) * scaleY), &z);
    return (float)(z & 0xffffff) / 16777215.0f;
}

/* The frame buffer's alpha channel holds the marks of triangles drawn into
   the depth buffer (PLAT_ZMARK). The usual format (RGB8) has none; the
   first time a game draws that way, the next frame switches to RGBA6
   (6 bits a channel, dithered: still more than the N64's 5). Alpha is then
   255 everywhere (the clear), 0 where marked, and only marking writes it. */
static int efbAlpha, efbAlphaWanted;

/* A game whose decals need the N64's whole rule: drawn where they lie on
   the surface, neither behind it nor well in front of it. GX tests one of
   the two; the other takes the frame buffer's alpha (decal_mark) and up to
   four draws for one. Hybrid Heaven draws a coloured box round the hidden
   part of a fighter: only its line across the body is to be seen. */
extern const int n64rt_decals_both_sides __attribute__((weak));
static int decal_masked(const PlatDrawState *st) {
    return st->z_decal && st->z_test && !st->ortho && !st->z_fixed && !st->at_near && st->zmark == PLAT_ZMARK_NONE &&
           &n64rt_decals_both_sides != NULL && n64rt_decals_both_sides;
}

static void set_pixel_format(void) {
    GX_SetPixelFmt(efbAlpha ? GX_PF_RGBA6_Z24 : GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetDither(efbAlpha ? GX_TRUE : GX_FALSE);
    GX_SetAlphaUpdate(efbAlpha ? GX_FALSE : GX_TRUE);
}

static void copy_done_cb(u16 token);

/* Everything GX needs, from scratch: at start-up and after a GPU reset. */
static void gx_setup(void) {
    gx_writer();
    GXColor black = { 0, 0, 0, 255 };
    Mtx ident;

    /* Cleared through the cache, then forced out of it before the GPU reads
       the FIFO (libogc's GX_InitFifoBase notes; GX_Init does not): written
       back later, the cleared lines landed on commands the write-gather pipe
       had put there since, and the GPU locked up again (on the Wii only,
       mostly right after the reset that follows a lock-up: Banjo-Kazooie's
       lair, 2026-12-11). */
    memset(gxFifo, 0, FIFO_SIZE);
    DCFlushRange(gxFifo, FIFO_SIZE);
    GX_Init(gxFifo, FIFO_SIZE);
    fifoGood = MEM_VIRTUAL_TO_PHYSICAL(gxFifo);
    GX_SetDrawDoneCallback(gpu_done_cb);
    GX_SetDrawSyncCallback(copy_done_cb);
    GX_SetCopyClear(black, GX_MAX_Z24);

    apply_mode();
    GX_SetDispCopyGamma(GX_GM_1_0);
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetColorUpdate(GX_TRUE);
    set_pixel_format();

    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);

    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);

    /* Not guMtxIdentity(): libogc's gu.o also defines guPerspective/guOrtho/
       guLookAt with different signatures from the N64 ones the game calls. */
    memset(ident, 0, sizeof(ident));
    ident[0][0] = ident[1][1] = ident[2][2] = 1.0f;
    GX_LoadPosMtxImm(ident, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);

}

void plat_gfx_init(void) {
    /* In MEM1, with the program's own data. From the heap it landed in MEM2
       in some games (where the N64's memory takes MEM1), and exactly those
       locked the GPU up on the Wii now and then ("GPU did not finish",
       Banjo-Kazooie, Perfect Dark, Goemon, Turok 2), while those with it in MEM1 never did (Diddy Kong Racing,
       BattleTanx 1 and 2; 2026-12-11). Dolphin minds neither. */
    static u8 fifoMem[FIFO_SIZE] __attribute__((aligned(32)));
    gxFifo = fifoMem;
    plat_log("n64rt gfx: GPU command FIFO at %p, %u KB", gxFifo, FIFO_SIZE / 1024);
    gx_setup();
    /* Start from a cleared frame. */
    GX_CopyDisp(wii_xfb[0], GX_TRUE);
    GX_DrawDone();
}

static float viewport[4]; /* the last one asked for */

void plat_gfx_viewport(float x, float y, float w, float h) {
    gx_writer();
    viewport[0] = x;
    viewport[1] = y;
    viewport[2] = w;
    viewport[3] = h;
#ifdef N64RT_SCREENSHOTS
    {
        static unsigned int odd;
        if (odd < 20 && !(__builtin_fabsf(x) < 1e4f && __builtin_fabsf(y) < 1e4f && w > 0.5f && w < 1e4f &&
                          __builtin_fabsf(h) > 0.5f && __builtin_fabsf(h) < 1e4f)) {
            odd++;
            plat_log("n64rt gfx: odd viewport at frame %u: %g %g %g %g", frameCount, (double)x, (double)y, (double)w,
                     (double)h);
        }
    }
#endif
    set_viewport(offX + x * scaleX, offY + y * scaleY, w * scaleX, h * scaleY);
}

void plat_gfx_scissor(int x0, int y0, int x1, int y1) {
    gx_writer();
    int maxW = gfxMode->fbWidth, maxH = drawnH;
    int sx = (int)(offX + x0 * scaleX), sy = (int)(offY + y0 * scaleY);
    int sw = (int)(offX + x1 * scaleX) - sx, sh = (int)(offY + y1 * scaleY) - sy;
    /* Never draw into the borders, whatever the game asks for. */
    if (sx < (int)offX) { sw -= (int)offX - sx; sx = (int)offX; }
    if (sy < (int)offY) { sh -= (int)offY - sy; sy = (int)offY; }
    maxW -= (int)offX;
    maxH -= (int)offY;
    if (sx + sw > maxW) sw = maxW - sx;
    if (sy + sh > maxH) sh = maxH - sy;
    if (sw < 0) sw = 0;
    if (sh < 0) sh = 0;
    GX_SetScissor(sx, sy, sw, sh);
}

/* ------------------------------------------------------------------ */
/* Textures                                                             */
/* ------------------------------------------------------------------ */

unsigned int plat_gfx_tex_create(const unsigned char *rgba, int w, int h) {
    int id, bw = (w + 3) & ~3, bh = (h + 3) & ~3;
    int bx, by, x, y;
    unsigned char *data, *o;
    TexSlot *slot = NULL;

    id = free_slot();
    if (id == 0) return 0;
    slot = &textures[id];

    if (texBytes + bw * bh * 4 > TEX_BYTES_MAX) return 0;
    data = memalign(32, bw * bh * 4);
    if (data == NULL) return 0;
    slot->bytes = bw * bh * 4;
    texBytes += slot->bytes;

    /* GX_TF_RGBA8: 4x4 blocks, each 16 AR pairs followed by 16 GB pairs.
       Pixels past the edge repeat the last row/column so clamping looks right. */
    o = data;
    for (by = 0; by < bh; by += 4) {
        for (bx = 0; bx < bw; bx += 4) {
            for (y = 0; y < 4; y++) {
                for (x = 0; x < 4; x++) {
                    int px = bx + x < w ? bx + x : w - 1, py = by + y < h ? by + y : h - 1;
                    const unsigned char *p = rgba + (py * w + px) * 4;
                    *o++ = p[3];
                    *o++ = p[0];
                }
            }
            for (y = 0; y < 4; y++) {
                for (x = 0; x < 4; x++) {
                    int px = bx + x < w ? bx + x : w - 1, py = by + y < h ? by + y : h - 1;
                    const unsigned char *p = rgba + (py * w + px) * 4;
                    *o++ = p[1];
                    *o++ = p[2];
                }
            }
        }
    }
    DCFlushRange(data, bw * bh * 4);

    slot->data = data;
    slot->gen = ++texGen;
    GX_InitTexObj(&slot->obj, data, w, h, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    return id;
}

/* The picture drawn so far (0) and the last frame's (1) as textures, copied
   by the GPU itself: for games that draw their frame buffer back over itself
   (Goemon's shimmer under water, its Impact battles' ripple, the staff
   roll's shrinking picture) or the last one behind the new (its intro's
   afterimage). */
static struct {
    unsigned int id;
    int w, h;
} screenTex[2];
static unsigned int lastWanted; /* the frame that last asked for the last picture, + 1 */
static unsigned int lastKept;   /* the frame whose picture it holds, + 1 */

unsigned int plat_gfx_screen_tex(int last, float *w, float *h, float *x0, float *y0) {
    int fw = gfxMode->fbWidth, fh = drawnH, id;
    last = last != 0;
    if (last) lastWanted = frameCount + 1;
    if (screenTex[last].id != 0 && (screenTex[last].w != fw || screenTex[last].h != fh)) {
        /* the video mode changed */
        plat_gfx_tex_destroy(screenTex[last].id);
        screenTex[last].id = 0;
    }
    if (screenTex[last].id == 0) {
        unsigned int size = GX_GetTexBufferSize((u16)fw, (u16)fh, GX_TF_RGB565, GX_FALSE, 0);
        id = free_slot();
        if (id == 0) return 0;
        textures[id].data = memalign(32, size);
        if (textures[id].data == NULL) return 0;
        memset(textures[id].data, 0, size);
        DCFlushRange(textures[id].data, size);
        textures[id].gen = ++texGen;
        GX_InitTexObj(&textures[id].obj, textures[id].data, (u16)fw, (u16)fh, GX_TF_RGB565, GX_CLAMP, GX_CLAMP,
                      GX_FALSE);
        screenTex[last].id = (unsigned int)id;
        screenTex[last].w = fw;
        screenTex[last].h = fh;
        plat_log("n64rt gfx: the %s is read as a texture (%d x %d)", last ? "last frame's picture" : "picture drawn so far",
                 fw, fh);
    }
    *w = fw / scaleX;
    *h = fh / scaleY;
    *x0 = offX / scaleX;
    *y0 = offY / scaleY;
    return screenTex[last].id;
}

int plat_gfx_last_ready(void) {
    float f;
    return plat_gfx_screen_tex(1, &f, &f, &f, &f) != 0 && lastKept != 0 && frameCount + 1 - lastKept <= 1;
}

static void copy_screen_tex(int last) {
    GXRModeObj *rm = gfxMode;
    if (screenTex[last].id == 0) return;
    if (last) lastKept = frameCount + 1;
    gpuSent++;
    /* Without the display copy's vertical filter, which would blur the
       picture a little more with every pass. */
    GX_SetCopyFilter(GX_FALSE, rm->sample_pattern, GX_FALSE, rm->vfilter);
    GX_SetTexCopySrc(0, 0, (u16)screenTex[last].w, (u16)screenTex[last].h);
    GX_SetTexCopyDst((u16)screenTex[last].w, (u16)screenTex[last].h, GX_TF_RGB565, GX_FALSE);
    GX_CopyTex(textures[screenTex[last].id].data, GX_FALSE);
    GX_PixModeSync();
    GX_InvalidateTexAll();
    GX_SetCopyFilter(rm->aa, rm->sample_pattern, GX_TRUE, rm->vfilter);
}

/* Before the game's own frame is copied out (and cleared): kept as the last
   picture while the game keeps asking for it. */
static void keep_picture(void) {
    if (lastWanted != 0 && frameCount + 1 - lastWanted < 4) copy_screen_tex(1);
}

static int is_pow2(int v);

/* A texel of a GX_TF_RGBA8 texture: 4 x 4 blocks of 32 bytes of alpha and
   red, then 32 of green and blue. */
static unsigned char *rgba8_at(unsigned char *data, int w, int x, int y) {
    return data + ((y >> 2) * ((w + 3) >> 2) + (x >> 2)) * 64 + ((y & 3) * 4 + (x & 3)) * 2;
}

static int wrapped(int x, int n, int mode) {
    if (mode == PLAT_WRAP_CLAMP) return x < 0 ? 0 : x >= n ? n - 1 : x;
    if (mode == PLAT_WRAP_MIRROR) {
        x = ((x % (2 * n)) + 2 * n) % (2 * n);
        return x < n ? x : 2 * n - 1 - x;
    }
    return ((x % n) + n) % n;
}

/* The texture at normalised (s, t), filtered: A, R, G, B. */
static void rgba8_sample(const TexSlot *tex, float s, float t, int wrapS, int wrapT, float out[4]) {
    int w = GX_GetTexObjWidth((GXTexObj *)&tex->obj), h = GX_GetTexObjHeight((GXTexObj *)&tex->obj), i, c;
    float x = s * w - 0.5f, y = t * h - 0.5f;
    int x0 = (int)__builtin_floorf(x), y0 = (int)__builtin_floorf(y);
    float fx = x - x0, fy = y - y0;
    for (c = 0; c < 4; c++) out[c] = 0.0f;
    for (i = 0; i < 4; i++) {
        const unsigned char *p = rgba8_at(tex->data, w, wrapped(x0 + (i & 1), w, wrapS), wrapped(y0 + (i >> 1), h, wrapT));
        float k = ((i & 1) ? fx : 1.0f - fx) * ((i >> 1) ? fy : 1.0f - fy);
        out[0] += p[0] * k;
        out[1] += p[1] * k;
        out[2] += p[32] * k;
        out[3] += p[33] * k;
    }
}

/* The level drawn when a texel of the texture covers 1 / lod pixels: the
   grain and the texture mixed as the RDP does there (LOD_FRACTION = lod,
   but no less than the game's least). */
static void grain_level(unsigned char *dst, int w, int h, const TexSlot *tex, const PlatGrain *g, float lod) {
    float k = lod > g->least ? lod : g->least, a[4], b[4];
    int x, y, c;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            unsigned char *p = rgba8_at(dst, w, x, y);
            float s = (x + 0.5f) / w, t = (y + 0.5f) / h;
            rgba8_sample(tex, s, t, g->tex_wrap_s, g->tex_wrap_t, a);
            rgba8_sample(&textures[g->id], s * g->scale[0] + g->offset[0], t * g->scale[1] + g->offset[1], g->wrap_s,
                         g->wrap_t, b);
            for (c = 0; c < 4; c++) b[c] += (a[c] - b[c]) * k + 0.5f;
            p[0] = (unsigned char)b[0];
            p[1] = (unsigned char)b[1];
            p[32] = (unsigned char)b[2];
            p[33] = (unsigned char)b[3];
        }
}

unsigned int plat_gfx_tex_mip(const unsigned int *ids, int n) {
    return n < 2 ? 0 : plat_gfx_tex_grain(ids, n, NULL);
}

unsigned int plat_gfx_tex_grain(const unsigned int *levels, int n, const PlatGrain *grain) {
    int i, k, id, w, h, size = 0, off = 0, up = grain != NULL ? 2 : 0, all = n + (grain != NULL);
    unsigned int ids[9];
    unsigned char *data;
    MipEntry *free_entry = NULL;
    gx_writer();
    if (n < 1 || n > 8) return 0;
    for (k = 0; k < n; k++) ids[k] = levels[k];
    if (grain != NULL) ids[n++] = grain->id;
    for (k = 0; k < n; k++)
        if (ids[k] == 0 || ids[k] >= MAX_TEXTURES || textures[ids[k]].data == NULL) return 0;
    for (i = 0; i < MAX_MIPS; i++) {
        MipEntry *e = &mips[i];
        if (e->id == 0) {
            if (free_entry == NULL) free_entry = e;
            continue;
        }
        if (e->n != n || e->grained != (grain != NULL)) continue;
        if (grain != NULL && memcmp(&e->grain, grain, sizeof(*grain)) != 0) continue;
        for (k = 0; k < n; k++)
            if (e->ids[k] != ids[k] || e->gens[k] != textures[ids[k]].gen) break;
        if (k == n) return e->id;
    }
    if (free_entry == NULL) return 0;
    if (grain != NULL) n--;

    /* Each level half the last (down to 1), the first a power of two: the
       GPU's mipmaps. In GX_TF_RGBA8 each level is whole 4x4 blocks, as the
       levels' own textures are laid out, so their data is put end to end. */
    w = GX_GetTexObjWidth(&textures[ids[0]].obj);
    h = GX_GetTexObjHeight(&textures[ids[0]].obj);
    if (!is_pow2(w) || !is_pow2(h)) return 0;
    for (k = 0; k < n; k++) {
        int lw = w >> k, lh = h >> k;
        if (lw < 1) lw = 1;
        if (lh < 1) lh = 1;
        if (GX_GetTexObjWidth(&textures[ids[k]].obj) != lw || GX_GetTexObjHeight(&textures[ids[k]].obj) != lh)
            return 0;
        size += ((lw + 3) & ~3) * ((lh + 3) & ~3) * 4;
    }
    /* The grain's levels, four and two times the texture's size: that near,
       the RDP mixes it in. */
    while (up > 0 && ((w << up) > 1024 || (h << up) > 1024 || ((w * h * 4) << (2 * up)) > 256 * 1024)) up--;
    if (grain != NULL) {
        static int told;
        if (told++ < 8)
            plat_log("n64rt gfx: grain over a %d x %d texture at frame %u: %g x %g of it, the texture at least %g, %d levels above",
                     w, h, frameCount, (double)grain->scale[0], (double)grain->scale[1], (double)grain->least, up);
    }
    if (n + up < 2) return 0;
    for (k = 1; k <= up; k++) size += (((w << k) + 3) & ~3) * (((h << k) + 3) & ~3) * 4;
    id = free_slot();
    if (id == 0) return 0;
    data = memalign(32, size);
    if (data == NULL) return 0;
    for (k = up; k > 0; k--) {
        grain_level(data + off, w << k, h << k, &textures[ids[0]], grain, 1.0f / (float)(1 << k));
        off += (((w << k) + 3) & ~3) * (((h << k) + 3) & ~3) * 4;
    }
    for (k = 0; k < n; k++) {
        int lw = w >> k, lh = h >> k, bytes;
        if (lw < 1) lw = 1;
        if (lh < 1) lh = 1;
        bytes = ((lw + 3) & ~3) * ((lh + 3) & ~3) * 4;
        memcpy(data + off, textures[ids[k]].data, bytes);
        off += bytes;
    }
    DCFlushRange(data, size);
    textures[id].data = data;
    textures[id].bytes = size;
    texBytes += size;
    textures[id].gen = ++texGen;
    GX_InitTexObj(&textures[id].obj, data, w << up, h << up, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_TRUE);
    /* Edge LOD: the level from the neighbouring pixels to the right and
       below, as the RDP takes it. */
    GX_InitTexObjLOD(&textures[id].obj, GX_LIN_MIP_LIN, GX_LINEAR, 0.0f, (f32)(n + up - 1), 0.0f, GX_FALSE, GX_TRUE,
                     GX_ANISO_1);
    free_entry->id = id;
    free_entry->n = all;
    free_entry->grained = grain != NULL;
    if (grain != NULL) free_entry->grain = *grain;
    for (k = 0; k < all; k++) {
        free_entry->ids[k] = ids[k];
        free_entry->gens[k] = textures[ids[k]].gen;
    }
    return id;
}

void plat_gfx_tex_destroy(unsigned int id) {
    gx_writer();
    if (id == 0 || id >= MAX_TEXTURES || textures[id].data == NULL) return;
    /* The GP may still be reading this texture from an earlier draw. Not
       when nothing was sent since it was last idle: the cache frees many at
       once, and a wait for each (a quarter of a millisecond at least) held
       the main loop 190 ms in Hot Wheels' countdown, which the game's
       clock skipped (2026-12-19). */
    if (gpuSent != gpuSentIdle) gpu_wait("freeing a texture");
    GX_InvalidateTexAll();
    free(textures[id].data);
    textures[id].data = NULL;
    texBytes -= textures[id].bytes;
    textures[id].bytes = 0;
    if ((int)id < firstFree) firstFree = (int)id;
    {
        /* A mipmapped texture goes with any of its levels. */
        int i, k;
        for (i = 0; i < MAX_MIPS; i++) {
            MipEntry *e = &mips[i];
            if (e->id == 0) continue;
            if (e->id == id) {
                e->id = 0;
                continue;
            }
            for (k = 0; k < e->n; k++)
                if (e->ids[k] == id) break;
            if (k < e->n) {
                if (textures[e->id].data != NULL) {
                    free(textures[e->id].data);
                    textures[e->id].data = NULL;
                    texBytes -= textures[e->id].bytes;
                    textures[e->id].bytes = 0;
                    if ((int)e->id < firstFree) firstFree = (int)e->id;
                }
                e->id = 0;
            }
        }
    }
}

static int is_pow2(int v) { return v > 0 && (v & (v - 1)) == 0; }

static u8 gx_wrap(int mode, int size) {
    if (!is_pow2(size)) return GX_CLAMP; /* GX can only repeat power-of-two sizes */
    if (mode == PLAT_WRAP_REPEAT) return GX_REPEAT;
    if (mode == PLAT_WRAP_MIRROR) return GX_MIRROR;
    return GX_CLAMP;
}

/* ------------------------------------------------------------------ */
/* N64 colour combiner -> TEV                                           */
/* ------------------------------------------------------------------ */

#define ARG_ZERO 0xFE
#define ARG_ONE 0xFF /* alpha only: no GX_CA_ONE, so a konst register is used */
#define ARG_PRIM_LOD 0xFD /* alpha only: constant register 2 */

typedef struct {
    u8 a, b, c, d;
    u8 sub, clamp;
} Half;

enum { IN_A, IN_B, IN_C, IN_D };

static int noiseFromMap; /* this draw's NOISE comes from texture map 0 */

/* The RDP's NOISE is one of 8 levels per pixel, ((rand & 7) << 6) | 0x20 as
   a 9-bit signed value: 32, 96, 160, 224, 288, 352, -96, -32. The TEV takes
   0-255, so the last four are clamped: a quarter of the pixels black, a
   quarter white, as the combiner's clamp leaves them when NOISE is used as
   is (angrylion-rdp-plus's grain, std 96, against 74 for an even spread:
   Hybrid Heaven's opening static, 2026-12-20). */
static const u8 noiseLevels[8] = { 32, 96, 160, 224, 255, 255, 0, 0 };

/* Whether the combiner reads NOISE (colour input A = 7) in a cycle it uses. */
static int uses_noise(const PlatDrawState *st) {
    unsigned int hi = st->combine_hi;
    return ((hi >> 5) & 0xF) == 7 || (st->two_cycle && ((hi >> 20) & 0xF) == 7);
}

/* A 64x64 random intensity texture on texture map 0, its coordinates made
   from the vertex positions (clip space: divided by w, about one texel per
   screen pixel at 640 wide), moved by a random amount on every draw so the
   noise changes each frame as the RDP's does. Texture coordinate 0 is
   free: the draw is untextured. */
static int noiseTexgen;
static void noise_bind(int ortho) {
    static u8 tex[64 * 64] __attribute__((aligned(32)));
    static GXTexObj obj;
    static int made;
    static u32 seed = 0x9E3779B9u;
    float offS, offT;
    Mtx m;
    if (!made) {
        int i;
        u32 r = 0x2545F491u;
        for (i = 0; i < 64 * 64; i++) {
            r = r * 1664525u + 1013904223u;
            tex[i] = noiseLevels[r >> 29];
        }
        DCFlushRange(tex, sizeof(tex));
        GX_InitTexObj(&obj, tex, 64, 64, GX_TF_I8, GX_REPEAT, GX_REPEAT, GX_FALSE);
        GX_InitTexObjFilterMode(&obj, GX_NEAR, GX_NEAR);
        made = 1;
    }
    GX_LoadTexObj(&obj, GX_TEXMAP0);
    seed = seed * 1664525u + 1013904223u;
    offS = (float)(seed >> 26);
    offT = (float)((seed >> 20) & 63);
    memset(m, 0, sizeof(m));
    m[0][0] = 5.0f;
    m[1][1] = 3.75f;
    if (ortho) {
        m[0][3] = offS;
        m[1][3] = offT;
        m[2][3] = 1.0f;
    } else {
        /* Positions are (x, y, -w): q = w, s = 5x + offS w. */
        m[0][2] = -offS;
        m[1][2] = -offT;
        m[2][2] = -1.0f;
    }
    GX_LoadTexMtxImm(m, GX_TEXMTX1, GX_MTX3x4);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX1);
    noiseTexgen = 1;
}

/* With a second texture, TEXEL1 is sampled by a stage of its own into TEV
   register 0 (tex1 = 1). */
static u8 color_arg(int v, int which, int first, int textured, int tex1) {
    switch (v) {
        case 0: return first ? GX_CC_ZERO : GX_CC_CPREV;
        case 2: if (tex1) return GX_CC_C0; /* fall through */
        case 1: return textured ? GX_CC_TEXC : GX_CC_ONE;
        case 3: return GX_CC_C1;
        case 4: return GX_CC_RASC;
        case 5: return GX_CC_C2;
    }
    /* NOISE (A only): per-pixel random on the RDP. An untextured draw
       samples a random texture laid over the screen (noise_bind); a textured
       one, whose texture map is taken, gets a random grey per draw in
       constant colour 3 (setup_tev). Hybrid Heaven's pale flash (one grey for the whole screen
       flickered from dark to bright each frame). */
    if (which == IN_A && v == 7) return noiseFromMap ? GX_CC_TEXC : GX_CC_KONST;
    if (which == IN_A || which == IN_D) return v == 6 ? GX_CC_ONE : GX_CC_ZERO;
    if (which == IN_C) {
        switch (v) {
            case 7: return first ? GX_CC_ZERO : GX_CC_APREV;
            case 9: if (tex1) return GX_CC_A0; /* fall through */
            case 8: return textured ? GX_CC_TEXA : GX_CC_ONE;
            case 10: return GX_CC_A1;
            case 11: return GX_CC_RASA;
            case 12: return GX_CC_A2;
            case 14: return GX_CC_KONST; /* PRIM_LOD_FRAC: constant register 2 (setup_tev) */
        }
    }
    return GX_CC_ZERO;
}

static u8 alpha_arg(int v, int which, int first, int textured, int tex1) {
    switch (v) {
        case 0: return (which == IN_C || first) ? ARG_ZERO : GX_CA_APREV;
        case 2: if (tex1) return GX_CA_A0; /* fall through */
        case 1: return textured ? GX_CA_TEXA : ARG_ONE;
        case 3: return GX_CA_A1;
        case 4: return GX_CA_RASA;
        case 5: return GX_CA_A2;
        case 6: return which == IN_C ? ARG_PRIM_LOD : ARG_ONE;
    }
    return ARG_ZERO;
}

/* Express (A - B) * C + D as one or two TEV operations.
   TEV computes d +/- ((1 - c) * a + c * b). */
static int build_halves(u8 A, u8 B, u8 C, u8 D, u8 zero, u8 prev, Half out[2]) {
    Half h = { zero, zero, zero, zero, 0, 1 };
    if (C == zero || (A == zero && B == zero)) {
        h.d = D;
        out[0] = h;
        return 1;
    }
    if (B == zero) {
        h.b = A; h.c = C; h.d = D;
        out[0] = h;
        return 1;
    }
    if (A == zero) {
        h.b = B; h.c = C; h.d = D; h.sub = 1;
        out[0] = h;
        return 1;
    }
    if (D == B) { /* linear interpolation */
        h.a = B; h.b = A; h.c = C;
        out[0] = h;
        return 1;
    }
    h.b = A; h.c = C; h.d = D; h.clamp = 0;
    out[0] = h;
    h.b = B; h.c = C; h.d = prev; h.sub = 1; h.clamp = 1;
    out[1] = h;
    return 2;
}

static u8 fix_alpha(u8 v, int *konst) {
    if (v == ARG_ZERO) return GX_CA_ZERO;
    if (v == ARG_ONE) {
        *konst |= 1;
        return GX_CA_KONST;
    }
    if (v == ARG_PRIM_LOD) {
        *konst |= 2;
        return GX_CA_KONST;
    }
    return v;
}

/* What the last draw left set on the GPU. Most draws differ from the one
   before in their texture and vertices only, and working out and sending
   the combiner's stages again costs the CPU as much as a few dozen
   vertices. Nothing else sets these; forgotten at every frame's end and when
   the GPU had to be reset. */
static struct {
    int known, textured, tex1, fromMap, two_cycle, fog;
    unsigned int hi, lo, prim, env, fogColor;
    int lod;
} tevSet;

static void forget_sent(void) { tevSet.known = projSet.known = 0; }

static void setup_tev(const PlatDrawState *st) {
    /* Exactly when plat_gfx_draw loaded the textures: a TEV stage that reads
       a texture map or coordinate that was not set up for this draw (no
       data, so no GX_LoadTexObj, one texture coordinate generated) is
       accepted by Dolphin but can hang the real GPU. */
    int textured = st->tex_id != 0 && st->tex_id < MAX_TEXTURES && textures[st->tex_id].data != NULL;
    int tex1 = textured && st->tex1_id != 0 &&
               st->tex1_id < MAX_TEXTURES && textures[st->tex1_id].data != NULL;
    int cycles = st->two_cycle ? 2 : 1;
    int cyc, stage = 0;
    unsigned int hi = st->combine_hi, lo = st->combine_lo;
    GXColor prim = { st->prim[0], st->prim[1], st->prim[2], st->prim[3] };
    GXColor env = { st->env[0], st->env[1], st->env[2], st->env[3] };

    unsigned int primNow, envNow, fogNow;

    memcpy(&primNow, st->prim, 4);
    memcpy(&envNow, st->env, 4);
    memcpy(&fogNow, st->fog_color, 4);
    if (!tevSet.known || tevSet.prim != primNow) GX_SetTevColor(GX_TEVREG1, prim);
    if (!tevSet.known || tevSet.env != envNow) GX_SetTevColor(GX_TEVREG2, env);
    tevSet.prim = primNow;
    tevSet.env = envNow;
    {
        static u32 noiseSeed = 0x2545F491;
        GXColor noise;
        noiseSeed = noiseSeed * 1664525u + 1013904223u;
        noise.r = noise.g = noise.b = noiseLevels[noiseSeed >> 29];
        noise.a = 255;
        GX_SetTevKColor(GX_KCOLOR3, noise);
    }
    if (st->prim_lod) {
        GXColor lod = { st->prim_lod, st->prim_lod, st->prim_lod, st->prim_lod };
        if (!tevSet.known || tevSet.lod != st->prim_lod) GX_SetTevKColor(GX_KCOLOR2, lod);
    }
    if (tevSet.known && tevSet.hi == hi && tevSet.lo == lo && tevSet.textured == textured && tevSet.tex1 == tex1 &&
        tevSet.fromMap == noiseFromMap && tevSet.two_cycle == st->two_cycle && tevSet.fog == st->fog &&
        tevSet.fogColor == fogNow && !tevSet.lod == !st->prim_lod) {
        tevSet.lod = st->prim_lod;
        return;
    }
    tevSet.known = 1;
    tevSet.hi = hi;
    tevSet.lo = lo;
    tevSet.textured = textured;
    tevSet.tex1 = tex1;
    tevSet.fromMap = noiseFromMap;
    tevSet.two_cycle = st->two_cycle;
    tevSet.fog = st->fog;
    tevSet.fogColor = fogNow;
    tevSet.lod = st->prim_lod;
    if (tex1) {
        /* Stage 0: the second texture into register 0. */
        GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD1, GX_TEXMAP1, GX_COLOR0A0);
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
        GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG0);
        GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
        GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVREG0);
        stage = 1;
    }

    for (cyc = 0; cyc < cycles; cyc++) {
        /* In one-cycle mode the RDP uses the second cycle's settings. */
        int second = st->two_cycle ? cyc : 1;
        int first = (cyc == 0);
        int ca, cb, cc, cd, aa, ab, ac, ad;
        Half ch[2], ah[2];
        int nc, na, n, i;

        if (!second) {
            ca = (hi >> 20) & 0xF; cc = (hi >> 15) & 0x1F; aa = (hi >> 12) & 7; ac = (hi >> 9) & 7;
            cb = (lo >> 28) & 0xF; cd = (lo >> 15) & 7; ab = (lo >> 12) & 7; ad = (lo >> 9) & 7;
        } else {
            ca = (hi >> 5) & 0xF; cc = hi & 0x1F;
            cb = (lo >> 24) & 0xF; aa = (lo >> 21) & 7; ac = (lo >> 18) & 7;
            cd = (lo >> 6) & 7; ab = (lo >> 3) & 7; ad = lo & 7;
        }

        if (st->two_cycle && cyc == 1) {
            /* In the second cycle the RDP's texture units are a step ahead:
               TEXEL0 is the next tile's texel and TEXEL1 the next pixel's
               (taken as the first tile's here). Dr. Mario 64 draws its
               panels this way: colour from tile 0, alpha from tile 1. */
#define SWAP_TEX(v) ((v) == 1 ? 2 : (v) == 2 ? 1 : (v))
            ca = SWAP_TEX(ca); cb = SWAP_TEX(cb); cd = SWAP_TEX(cd);
            cc = cc == 8 ? 9 : cc == 9 ? 8 : SWAP_TEX(cc);
            aa = SWAP_TEX(aa); ab = SWAP_TEX(ab); ac = SWAP_TEX(ac); ad = SWAP_TEX(ad);
#undef SWAP_TEX
        }
        /* Of 0 (or not set): nothing to blend in. */
        if (!st->prim_lod) {
            if (cc == 14) cc = 31;
            if (ac == 6) ac = 7;
        }
        nc = build_halves(color_arg(ca, IN_A, first, textured, tex1), color_arg(cb, IN_B, first, textured, tex1),
                          color_arg(cc, IN_C, first, textured, tex1), color_arg(cd, IN_D, first, textured, tex1),
                          GX_CC_ZERO, GX_CC_CPREV, ch);
        na = build_halves(alpha_arg(aa, IN_A, first, textured, tex1), alpha_arg(ab, IN_B, first, textured, tex1),
                          alpha_arg(ac, IN_C, first, textured, tex1), alpha_arg(ad, IN_D, first, textured, tex1),
                          ARG_ZERO, GX_CA_APREV, ah);
        n = nc > na ? nc : na;

        for (i = 0; i < n && stage < 8; i++, stage++) {
            Half c = { GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV, 0, 1 };
            Half a = { ARG_ZERO, ARG_ZERO, ARG_ZERO, GX_CA_APREV, 0, 1 };
            int konst = 0;
            u8 stg = GX_TEVSTAGE0 + stage;

            if (i < nc) c = ch[i];
            if (i < na) a = ah[i];

            GX_SetTevOrder(stg, GX_TEXCOORD0, (textured || noiseFromMap) ? GX_TEXMAP0 : GX_TEXMAP_NULL,
                           GX_COLOR0A0);
            GX_SetTevColorIn(stg, c.a, c.b, c.c, c.d);
            GX_SetTevColorOp(stg, c.sub ? GX_TEV_SUB : GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1,
                             c.clamp ? GX_TRUE : GX_FALSE, GX_TEVPREV);
            GX_SetTevAlphaIn(stg, fix_alpha(a.a, &konst), fix_alpha(a.b, &konst), fix_alpha(a.c, &konst),
                             fix_alpha(a.d, &konst));
            GX_SetTevAlphaOp(stg, a.sub ? GX_TEV_SUB : GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1,
                             a.clamp ? GX_TRUE : GX_FALSE, GX_TEVPREV);
            /* One constant a stage: 1 beside PRIM_LOD_FRAC in one alpha step
               is not possible (no game seen to need it). */
            GX_SetTevKAlphaSel(stg, konst == 2 ? GX_TEV_KASEL_K2_A : GX_TEV_KASEL_1);
            GX_SetTevKColorSel(stg, cc == 14 ? GX_TEV_KCSEL_K2 : GX_TEV_KCSEL_K3);
        }
    }
    /* Blender cycle 1 with fog: colour = mix(combined, fog, alpha), the
       shade's alpha or a fixed one. The fog colour goes through a constant
       register: the others are the second texture's, prim and env. */
    if (st->fog == 1 && stage < 16) {
        u8 stg = GX_TEVSTAGE0 + stage++;
        GXColor fog = { st->fog_color[0], st->fog_color[1], st->fog_color[2], 255 };
        GX_SetTevKColor(GX_KCOLOR0, fog);
        GX_SetTevKColorSel(stg, GX_TEV_KCSEL_K0);
        GX_SetTevOrder(stg, GX_TEXCOORD0, textured ? GX_TEXMAP0 : GX_TEXMAP_NULL, GX_COLOR0A0);
        GX_SetTevColorIn(stg, GX_CC_CPREV, GX_CC_KONST, GX_CC_RASA, GX_CC_ZERO);
        GX_SetTevColorOp(stg, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GX_SetTevAlphaIn(stg, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
        GX_SetTevAlphaOp(stg, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    } else if (st->fog == 2 && stage < 15) {
        /* colour * (1 - a), then + fog * a */
        int a = st->fog_color[3], i;
        GXColor fog = { (st->fog_color[0] * a + 127) / 255, (st->fog_color[1] * a + 127) / 255,
                        (st->fog_color[2] * a + 127) / 255, 255 };
        GXColor keep = { 255 - a, 255 - a, 255 - a, 255 };
        GX_SetTevKColor(GX_KCOLOR0, fog);
        GX_SetTevKColor(GX_KCOLOR1, keep);
        for (i = 0; i < 2; i++) {
            u8 stg = GX_TEVSTAGE0 + stage++;
            GX_SetTevKColorSel(stg, i ? GX_TEV_KCSEL_K0 : GX_TEV_KCSEL_K1);
            GX_SetTevOrder(stg, GX_TEXCOORD0, textured ? GX_TEXMAP0 : GX_TEXMAP_NULL, GX_COLOR0A0);
            if (i) GX_SetTevColorIn(stg, GX_CC_KONST, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
            else GX_SetTevColorIn(stg, GX_CC_ZERO, GX_CC_CPREV, GX_CC_KONST, GX_CC_ZERO);
            GX_SetTevColorOp(stg, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            GX_SetTevAlphaIn(stg, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
            GX_SetTevAlphaOp(stg, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        }
    }
    GX_SetNumTevStages(stage);
}

/* ------------------------------------------------------------------ */
/* Drawing                                                              */
/* ------------------------------------------------------------------ */

/* How far a triangle's texture coordinates may be moved along one axis
   without changing what is drawn: a whole, even number of the texture's
   sizes (even: right for a mirrored texture too) when the GPU repeats it,
   none when it clamps. The second texture's coordinates follow the first's
   times tex1_scale, so the move must be an even number of its sizes too. */
static int tc_movable(int wrap, int size) {
    return is_pow2(size) && (wrap == PLAT_WRAP_REPEAT || wrap == PLAT_WRAP_MIRROR);
}

static void emit_vertices(const PlatDrawState *st, const PlatVtx *v, int n) {
    int i;
#ifdef N64RT_SCREENSHOTS
    {
        /* Test script line "gfxpause": a real Wii's pauses mid-task. */
        extern unsigned int plat_test_pause_tris, plat_test_pause_us;
        static unsigned int tris;
        if (plat_test_pause_tris && (tris += n / 3) >= plat_test_pause_tris) {
            tris = 0;
            usleep(plat_test_pause_us);
        }
    }
    {
        /* Values a real GPU may not take (Dolphin takes anything): not
           finite, or far outside what the view and textures need. Logged
           to line up with Wii lock-ups. */
        static unsigned int odd;
        for (i = 0; i < n && odd < 40; i++) {
            const PlatVtx *p = &v[i];
            float m = 1e7f;
            if (!(__builtin_fabsf(p->x) < m && __builtin_fabsf(p->y) < m && __builtin_fabsf(p->z) < m &&
                  __builtin_fabsf(p->w) < m && __builtin_fabsf(p->s) < 1e5f && __builtin_fabsf(p->t) < 1e5f) ||
                (!st->ortho && !(p->w > 0.0f))) {
                odd++;
                plat_log("n64rt gfx: odd vertex at frame %u (draw of %d, vertex %d): x %g y %g z %g w %g s %g t %g "
                         "ortho %d tex %u",
                         frameCount, n, i, (double)p->x, (double)p->y, (double)p->z, (double)p->w, (double)p->s,
                         (double)p->t, st->ortho, st->tex_id);
            }
        }
    }
#endif
    /* Far from the texture's origin (a large repeating surface: the sea
       towards the horizon), a real Wii GPU's texture coordinates lose
       precision and the texture breaks up; Dolphin's do not. Each triangle's
       coordinates are moved near zero by whole repeats. */
    int moveS = 0, moveT = 0, tex1 = 0;
    float tcS = 0.0f, tcT = 0.0f;
    if (st->tex_id != 0 && st->tex_id < MAX_TEXTURES && textures[st->tex_id].data != NULL) {
        GXTexObj *obj = &textures[st->tex_id].obj;
        moveS = tc_movable(st->wrap_s, GX_GetTexObjWidth(obj));
        moveT = tc_movable(st->wrap_t, GX_GetTexObjHeight(obj));
        if (st->tex1_id != 0 && st->tex1_id < MAX_TEXTURES && textures[st->tex1_id].data != NULL) {
            GXTexObj *o1 = &textures[st->tex1_id].obj;
            tex1 = 1;
            if (!tc_movable(st->wrap1_s, GX_GetTexObjWidth(o1))) moveS = 0;
            if (!tc_movable(st->wrap1_t, GX_GetTexObjHeight(o1))) moveT = 0;
        }
    }
    gpuSent++;
    GX_Begin(GX_TRIANGLES, GX_VTXFMT0, n);
    for (i = 0; i < n; i++) {
        if (i % 3 == 0) {
            float ds = moveS ? 2.0f * __builtin_floorf(v[i].s * 0.5f) : 0.0f;
            float dt = moveT ? 2.0f * __builtin_floorf(v[i].t * 0.5f) : 0.0f;
            if (tex1) {
                float ms = ds * st->tex1_scale[0], mt = dt * st->tex1_scale[1];
                if (__builtin_fabsf(ms - 2.0f * __builtin_floorf(ms * 0.5f + 0.5f)) > 1e-3f) ds = 0.0f;
                if (__builtin_fabsf(mt - 2.0f * __builtin_floorf(mt * 0.5f + 0.5f)) > 1e-3f) dt = 0.0f;
            }
            tcS = ds;
            tcT = dt;
        }
        if (st->ortho) {
            float iw = v[i].w != 0.0f ? 1.0f / v[i].w : 1.0f;
            float z = v[i].z * iw;
            /* The N64 does not clip at the far plane (depth just saturates);
               GX would cut the geometry away there. */
            if (z > 0.9999f) z = 0.9999f;
            GX_Position3f32(v[i].x * iw, v[i].y * iw, z);
        } else {
            GX_Position3f32(v[i].x, v[i].y, -v[i].w);
        }
        GX_Color4u8(v[i].r, v[i].g, v[i].b, v[i].a);
        GX_TexCoord2f32(v[i].s - tcS, v[i].t - tcT);
    }
    GX_End();
}

static void load_projection(const PlatDrawState *st) {
    float near = 0.0f, far = 1.0f;
    Mtx44 proj;
    memset(proj, 0, sizeof(proj));
    proj[0][0] = 1.0f;
    proj[1][1] = 1.0f;
    if (st->ortho) {
        /* N64 depth -1..1 -> GX clip z -1..0 */
        proj[2][2] = 0.5f;
        proj[2][3] = -0.5f - (st->z_decal ? 0.0005f : 0.0f);
        proj[3][3] = 1.0f;
        if (st->z_fixed) {
            /* The depth a perspective draw (below) gives the same N64 depth. */
            proj[2][2] = 0.0f;
            proj[2][3] = -1.0f + 0.25f * (1.0f + st->z_at) - (st->z_decal ? 0.001f : 0.0f) + 1e-5f;
        }
        GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
    } else {
        /* Vertices are sent as (x, y, -w): GX's perspective w is -z_eye.
           The N64's near..far depth range goes to the nearer half of GX's
           (scale "span"): the N64 does not clip at the far plane (depth
           saturates), so geometry past it must stay inside GX's range too.
           A decal sits on the surface it decorates: pull it towards the
           viewer by what the N64's decal mode allows (decal_reach) so that
           it wins the depth test. */
        const float span = 0.5f;
        /* NEAR_EPS: geometry exactly on the near plane (Perfect Dark's menu
           title bars and borders, at z = -10 with the near plane at 10)
           has depth 0 here and, rounded a hair below, was clipped by GX;
           the N64 draws it. */
        const float NEAR_EPS = 1e-5f;
#ifdef N64RT_SCREENSHOTS
        {
            static unsigned int odd;
            if (odd < 20 && !(__builtin_fabsf(st->persp_a) < 1e6f && __builtin_fabsf(st->persp_b) < 1e9f)) {
                odd++;
                plat_log("n64rt gfx: odd projection at frame %u: a %g b %g", frameCount, (double)st->persp_a,
                         (double)st->persp_b);
            }
        }
#endif
        proj[2][2] = 1.0f - span * 0.5f * (1.0f + st->persp_a) - NEAR_EPS;
        if (st->z_decal > 0) proj[2][2] += span * 0.5f * (float)(1 << (st->z_decal - 1)) * (1.0f / 16384.0f);
        else if (st->z_decal < 0) proj[2][2] -= span * 0.5f * (float)(1 << (-st->z_decal - 1)) * (1.0f / 16384.0f);
        proj[2][3] = span * 0.5f * st->persp_b;
        if (st->at_near) {
            /* Depth over w the same everywhere, a hair past the plane. */
            proj[2][2] = 1.0f - NEAR_EPS;
            proj[2][3] = 0.0f;
        }
        if (st->z_fixed) {
            proj[2][2] = 1.0f - span * 0.5f * (1.0f + st->z_at) + (st->z_decal ? 0.002f * span : 0.0f) - NEAR_EPS;
            proj[2][3] = 0.0f;
            /* Exactly the same depth everywhere: worked out corner by corner
               it differs in the last bit, and where Tony Hawk's shadow lies
               over itself it was dark twice (the N64 draws only the first of
               two at the same depth). */
            near = far = 1.0f - proj[2][2];
        }
        proj[3][2] = -1.0f;
        GX_LoadProjectionMtx(proj, GX_PERSPECTIVE);
    }
    if (near != vpNear || far != vpFar) depth_range(near, far);
}

/* Marks (alpha 0) where the decal is too far in front of what is there: where
   it would still pass the depth test pushed away by its reach. */
static void decal_mark(const PlatDrawState *st, const PlatVtx *v, int n) {
    PlatDrawState away = *st;
    away.z_decal = -st->z_decal;
    load_projection(&away);
    GX_SetColorUpdate(GX_FALSE);
    GX_SetAlphaUpdate(GX_TRUE);
    GX_SetDstAlpha(GX_ENABLE, 0);
    GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GX_SetZMode(GX_TRUE, GX_LESS, GX_FALSE);
    emit_vertices(st, v, n);
    GX_SetDstAlpha(GX_DISABLE, 255);
    GX_SetAlphaUpdate(GX_FALSE);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetZMode(GX_TRUE, GX_LEQUAL, st->z_write ? GX_TRUE : GX_FALSE);
    load_projection(st);
}

void plat_gfx_draw(const PlatDrawState *st, const PlatVtx *v, int n) {
    int masked;
    gx_writer();
    {
        DrawNote *d = &drawNotes[drawNoteNext++ % DRAW_NOTES];
        d->frame = frameCount;
        d->n = n;
        d->tex = st->tex_id;
        d->texW = (st->tex_id && st->tex_id < MAX_TEXTURES && textures[st->tex_id].data)
                      ? GX_GetTexObjWidth(&textures[st->tex_id].obj) : 0;
        d->texH = (st->tex_id && st->tex_id < MAX_TEXTURES && textures[st->tex_id].data)
                      ? GX_GetTexObjHeight(&textures[st->tex_id].obj) : 0;
        d->wrapS = st->wrap_s;
        d->wrapT = st->wrap_t;
        d->combineHi = st->combine_hi;
        d->combineLo = st->combine_lo;
        d->twoCycle = st->two_cycle;
        d->ortho = st->ortho;
        d->blend = st->blend;
        d->alphaTest = st->alpha_test;
        d->zTest = st->z_test;
        d->tex1 = st->tex1_id;
        d->tex1W = (st->tex1_id && st->tex1_id < MAX_TEXTURES && textures[st->tex1_id].data)
                       ? GX_GetTexObjWidth(&textures[st->tex1_id].obj) : 0;
        d->tex1H = (st->tex1_id && st->tex1_id < MAX_TEXTURES && textures[st->tex1_id].data)
                       ? GX_GetTexObjHeight(&textures[st->tex1_id].obj) : 0;
        d->texAddr = (st->tex_id && st->tex_id < MAX_TEXTURES) ? (unsigned int)textures[st->tex_id].data : 0;
        d->wrap1S = st->wrap1_s;
        d->wrap1T = st->wrap1_t;
        d->fog = st->fog;
        d->zmark = st->zmark;
        d->linear = st->tex_linear;
        d->filled = 1;
        d->fifoEnd = drawNoteNext > 1 ? drawNotes[(drawNoteNext - 2) % DRAW_NOTES].fifoEnd : 0;
        lastNote = d;
    }
    if (n <= 0) return;
    masked = st->zmark == PLAT_ZMASKED || decal_masked(st);
    if ((st->zmark == PLAT_ZMARK || masked) && !efbAlpha) {
        /* Neither the marks nor what they mask until the next frame, which
           can mark (drawn unmasked, Pilotwings 64's shadow column flashed
           up for a frame). */
        if (st->zmark != PLAT_ZMASKED) efbAlphaWanted = 1;
        return;
    }
    if (st->tex_screen == 2) copy_screen_tex(0);

    if (!(projSet.known && projSet.ortho == st->ortho && projSet.z_decal == st->z_decal && projSet.z_fixed == st->z_fixed &&
          projSet.at_near == st->at_near && projSet.z_at == st->z_at && projSet.a == st->persp_a &&
          projSet.b == st->persp_b)) {
        load_projection(st);
        projSet.known = 1;
        projSet.ortho = st->ortho;
        projSet.z_decal = st->z_decal;
        projSet.z_fixed = st->z_fixed;
        projSet.at_near = st->at_near;
        projSet.z_at = st->z_at;
        projSet.a = st->persp_a;
        projSet.b = st->persp_b;
    }

    if (st->tex_id != 0 && st->tex_id < MAX_TEXTURES && textures[st->tex_id].data != NULL) {
        GXTexObj *obj = &textures[st->tex_id].obj;
        u8 filt = st->tex_linear ? GX_LINEAR : GX_NEAR, minFilt = filt;
        if (st->tex_mip > 0) minFilt = st->tex_linear ? GX_LIN_MIP_LIN : GX_NEAR_MIP_LIN;
        else if (st->tex_mip < 0) minFilt = st->tex_linear ? GX_LIN_MIP_NEAR : GX_NEAR_MIP_NEAR;
        GX_InitTexObjWrapMode(obj, gx_wrap(st->wrap_s, GX_GetTexObjWidth(obj)),
                              gx_wrap(st->wrap_t, GX_GetTexObjHeight(obj)));
        GX_InitTexObjFilterMode(obj, minFilt, filt);
        GX_LoadTexObj(obj, GX_TEXMAP0);
    }
    if (st->tex_id != 0 && st->tex1_id != 0 && st->tex1_id < MAX_TEXTURES &&
        textures[st->tex1_id].data != NULL) {
        GXTexObj *obj = &textures[st->tex1_id].obj;
        u8 filt = st->tex_linear ? GX_LINEAR : GX_NEAR;
        Mtx m;
        GX_InitTexObjWrapMode(obj, gx_wrap(st->wrap1_s, GX_GetTexObjWidth(obj)),
                              gx_wrap(st->wrap1_t, GX_GetTexObjHeight(obj)));
        GX_InitTexObjFilterMode(obj, filt, filt);
        GX_LoadTexObj(obj, GX_TEXMAP1);
        memset(m, 0, sizeof(m));
        m[0][0] = st->tex1_scale[0];
        m[0][3] = st->tex1_offset[0];
        m[1][1] = st->tex1_scale[1];
        m[1][3] = st->tex1_offset[1];
        GX_LoadTexMtxImm(m, GX_TEXMTX0, GX_MTX2x4);
        GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
        GX_SetNumTexGens(2);
    } else {
        GX_SetNumTexGens(1);
    }
    noiseFromMap = !(st->tex_id != 0 && st->tex_id < MAX_TEXTURES && textures[st->tex_id].data != NULL) &&
                   uses_noise(st);
    if (noiseFromMap) {
        noise_bind(st->ortho);
    } else if (noiseTexgen) {
        GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
        noiseTexgen = 0;
    }

    setup_tev(st);

    /* The N64 only draws a pixel that is strictly nearer than what is there
       (equal depth loses, so of two sprites at the same depth the first one
       drawn stays on top). Decals are the exception: they match the surface.
       Depth written without a test (Z_UPD alone): with the test off GX does
       not write either, so it is a test that every pixel passes. Tony Hawk's
       Pro Skater draws the skater's shadow at one fixed depth, then puts the
       floor's back this way with a clear sheet; without that, the feet and
       the board were behind the shadow (until 2026-12-30). */
    GX_SetZMode(st->z_test || st->z_write ? GX_TRUE : GX_FALSE,
                !st->z_test ? GX_ALWAYS : st->z_decal ? GX_LEQUAL : GX_LESS, st->z_write ? GX_TRUE : GX_FALSE);
    if (st->blend) {
        GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    } else {
        GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    }
    if (masked && st->zmark == PLAT_ZMARK_NONE) {
        GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
        GX_SetZCompLoc(GX_TRUE);
        decal_mark(st, v, n);
        if (st->blend) GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    }
    if (st->alpha_test) {
        GX_SetAlphaCompare(GX_GEQUAL, st->alpha_ref, GX_AOP_AND, GX_ALWAYS, 0);
        GX_SetZCompLoc(GX_FALSE); /* depth after texturing so discarded texels do not write z */
    } else {
        GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
        GX_SetZCompLoc(GX_TRUE);
    }

    if (st->zmark == PLAT_ZFAR) {
        /* Depth only, always written: the farthest (see plat.h). */
        GX_SetColorUpdate(GX_FALSE);
        GX_SetZMode(GX_TRUE, GX_ALWAYS, GX_TRUE);
        emit_vertices(st, v, n);
        GX_SetColorUpdate(GX_TRUE);
    } else if (st->zmark == PLAT_ZMARK) {
        /* The game writes depth 0 (nearest) where these pass the depth test:
           mark those pixels instead (alpha 0), nothing else. */
        GX_SetColorUpdate(GX_FALSE);
        GX_SetAlphaUpdate(GX_TRUE);
        GX_SetDstAlpha(GX_ENABLE, 0);
        GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
        GX_SetZMode(st->z_test ? GX_TRUE : GX_FALSE, GX_LEQUAL, GX_FALSE);
        emit_vertices(st, v, n);
        GX_SetDstAlpha(GX_DISABLE, 255);
        GX_SetAlphaUpdate(GX_FALSE);
        GX_SetColorUpdate(GX_TRUE);
    } else if (masked) {
        /* Drawn where not marked: on the N64 the depth test fails there
           (nothing is nearer than 0). The frame buffer's alpha says where
           (m: 1, or 0 where marked). Translucent: first make it this draw's
           alpha times m, then blend by it; afterwards set it back to 1. */
        if (st->blend) {
            GX_SetColorUpdate(GX_FALSE);
            GX_SetAlphaUpdate(GX_TRUE);
            GX_SetBlendMode(GX_BM_BLEND, GX_BL_DSTALPHA, GX_BL_ZERO, GX_LO_CLEAR);
            emit_vertices(st, v, n);
            GX_SetColorUpdate(GX_TRUE);
            GX_SetAlphaUpdate(GX_FALSE);
        }
        GX_SetBlendMode(GX_BM_BLEND, GX_BL_DSTALPHA, GX_BL_INVDSTALPHA, GX_LO_CLEAR);
        emit_vertices(st, v, n);
        GX_SetColorUpdate(GX_FALSE);
        GX_SetAlphaUpdate(GX_TRUE);
        GX_SetDstAlpha(GX_ENABLE, 255);
        GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
        GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
        GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
        emit_vertices(st, v, n);
        GX_SetDstAlpha(GX_DISABLE, 255);
        GX_SetAlphaUpdate(GX_FALSE);
        GX_SetColorUpdate(GX_TRUE);
    } else {
        emit_vertices(st, v, n);
    }
    if (lastNote) lastNote->fifoEnd = fifo_write_pos();
}

/* ------------------------------------------------------------------ */
/* Frame end                                                            */
/* ------------------------------------------------------------------ */

#ifdef N64RT_SCREENSHOTS
static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
static int dumpBlack; /* the output is black (osViBlack): the screenshot is too */

/* Dump the frame just copied to the external framebuffer (YUYV in memory) to
   the debug log at 320x240. Reading the EFB directly with GX_PeekARGB returns
   nothing under headless Dolphin, so the presented frame is used instead;
   Dolphin must be told to keep XFB copies in RAM (XFBToTextureEnable=False). */
/* QOI (qoiformat.org), RGB: a screenshot sent over the network or to the
   card. As hex text one took 460 KB and about 5 s to send, and the Wii's
   connection wedged during those sends (2026-12-11); QOI cuts the flat
   areas of N64 frames to little. Returns the size written to out (at most
   w * h * 4 + 22). */
static unsigned int qoi_encode(const unsigned char *rgb, int w, int h, unsigned char *out) {
    unsigned char index[64][3];
    unsigned char seen[64];
    unsigned int p = 0;
    int i, n = w * h, run = 0;
    unsigned char pr = 0, pg = 0, pb = 0;
    memset(seen, 0, sizeof(seen));
    out[p++] = 'q'; out[p++] = 'o'; out[p++] = 'i'; out[p++] = 'f';
    out[p++] = w >> 24; out[p++] = w >> 16; out[p++] = w >> 8; out[p++] = w;
    out[p++] = h >> 24; out[p++] = h >> 16; out[p++] = h >> 8; out[p++] = h;
    out[p++] = 3;
    out[p++] = 0;
    for (i = 0; i < n; i++) {
        unsigned char r = rgb[i * 3], g = rgb[i * 3 + 1], b = rgb[i * 3 + 2];
        int k;
        if (r == pr && g == pg && b == pb) {
            run++;
            if (run == 62 || i == n - 1) {
                out[p++] = 0xC0 | (run - 1);
                run = 0;
            }
            continue;
        }
        if (run) {
            out[p++] = 0xC0 | (run - 1);
            run = 0;
        }
        k = (r * 3 + g * 5 + b * 7 + 255 * 11) % 64;
        if (seen[k] && index[k][0] == r && index[k][1] == g && index[k][2] == b) {
            out[p++] = k;
        } else {
            signed char vr = (signed char)(r - pr), vg = (signed char)(g - pg), vb = (signed char)(b - pb);
            signed char vgr = vr - vg, vgb = vb - vg;
            seen[k] = 1;
            index[k][0] = r; index[k][1] = g; index[k][2] = b;
            if (vr > -3 && vr < 2 && vg > -3 && vg < 2 && vb > -3 && vb < 2) {
                out[p++] = 0x40 | (vr + 2) << 4 | (vg + 2) << 2 | (vb + 2);
            } else if (vgr > -9 && vgr < 8 && vg > -33 && vg < 32 && vgb > -9 && vgb < 8) {
                out[p++] = 0x80 | (vg + 32);
                out[p++] = (vgr + 8) << 4 | (vgb + 8);
            } else {
                out[p++] = 0xFE; out[p++] = r; out[p++] = g; out[p++] = b;
            }
        }
        pr = r; pg = g; pb = b;
    }
    for (i = 0; i < 7; i++) out[p++] = 0;
    out[p++] = 1;
    return p;
}

void plat_gfx_dump_xfb(const unsigned char *xfb, unsigned int label) {
    static const char hex[] = "0123456789abcdef";
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static unsigned char *rgbBuf, *qoiBuf;
    static unsigned int bufPixels;
    extern int plat_test_fullres;
    int width = wii_rmode->fbWidth, height = wii_rmode->xfbHeight;
    /* 320x240, every other pixel and line; "fullres": the whole frame. */
    int outW = plat_test_fullres ? width / 32 * 32 : 320, outH = plat_test_fullres ? height : 240;
    int x, y, chunk;
    char line[32 * 6 + 1];

    if (bufPixels < (unsigned int)(outW * outH)) {
        free(rgbBuf);
        free(qoiBuf);
        bufPixels = outW * outH;
        rgbBuf = malloc(bufPixels * 3);
        qoiBuf = malloc(bufPixels * 4 + 22);
        if (rgbBuf == NULL || qoiBuf == NULL) bufPixels = 0;
    }
    for (y = 0; y < outH; y++) {
        const unsigned char *row = xfb + ((y * height) / outH) * width * 2;
        for (chunk = 0; chunk < outW / 32; chunk++) {
            char *o = line;
            for (x = chunk * 32; x < chunk * 32 + 32; x++) {
                int px = (x * width) / outW;
                const unsigned char *p = row + (px & ~1) * 2; /* Y0 U Y1 V */
                int c = p[(px & 1) ? 2 : 0] - 16, d = p[1] - 128, e = p[3] - 128;
                if (dumpBlack) c = -16, d = e = 0;
                int r = clamp255((298 * c + 409 * e + 128) >> 8);
                int g = clamp255((298 * c - 100 * d - 208 * e + 128) >> 8);
                int b = clamp255((298 * c + 516 * d + 128) >> 8);
                if (bufPixels) {
                    unsigned char *q = rgbBuf + (y * outW + x) * 3;
                    q[0] = r; q[1] = g; q[2] = b;
                }
                *o++ = hex[r >> 4]; *o++ = hex[r & 15];
                *o++ = hex[g >> 4]; *o++ = hex[g & 15];
                *o++ = hex[b >> 4]; *o++ = hex[b & 15];
            }
            *o = 0;
            /* Dolphin's log (run-headless.sh): hex rows, as ever. */
            OSReport("IMG %u %d %d %s\n", label, y, chunk, line);
            if (!bufPixels) {
                char sd[32 * 6 + 32];
                snprintf(sd, sizeof(sd), "IMG %u %d %d %s", label, y, chunk, line);
                plat_test_sdlog(sd, 0);
            }
        }
    }
    if (bufPixels) {
        /* The network and the card: "IMQ <frame> <w> <h> <part> <base64
           of QOI>", 144 bytes a line (log2png.py). */
        unsigned int size = qoi_encode(rgbBuf, outW, outH, qoiBuf), off, part = 0;
        char sd[64 + 192 + 1];
        for (off = 0; off < size; off += 144, part++) {
            unsigned int n = size - off < 144 ? size - off : 144, i;
            char *o = sd + snprintf(sd, 64, "IMQ %u %d %d %u ", label, outW, outH, part);
            for (i = 0; i < n; i += 3) {
                unsigned int v = qoiBuf[off + i] << 16 | (i + 1 < n ? qoiBuf[off + i + 1] << 8 : 0) |
                                 (i + 2 < n ? qoiBuf[off + i + 2] : 0);
                *o++ = b64[v >> 18 & 63];
                *o++ = b64[v >> 12 & 63];
                *o++ = i + 1 < n ? b64[v >> 6 & 63] : '=';
                *o++ = i + 2 < n ? b64[v & 63] : '=';
            }
            *o = 0;
            plat_test_sdlog(sd, 0);
        }
    }
    OSReport("IMGEND %u\n", label);
    {
        char sd[32];
        snprintf(sd, sizeof(sd), "IMGEND %u", label);
        plat_test_sdlog(sd, 1);
    }
}
#endif

#ifdef N64RT_SCREENSHOTS
static volatile unsigned int shotLabel;
static void *volatile shotXfb;
static volatile u16 shotToken;
static u16 lastToken; /* show_when_copied */
static unsigned char *checkPics[4]; /* fps=60-check: see check_begin */
static volatile unsigned int checkLabel;
static volatile int checkCount;

/* Test builds: called at every retrace on the platform's thread. It sends
   the GPU nothing (a game thread may be in the middle of a draw: see
   plat_gfx_busy); it waits for the sync token that follows the frame's copy
   (show_when_copied) by reading the GPU's token register. */
void plat_gfx_take_shot(void) {
    int us; /* not the GX thread: see gx_writer */
    if (checkLabel) {
        int i; /* F itself last: a run may stop at its last screenshot */
        for (i = checkCount - 1; i >= 0; i--) plat_gfx_dump_xfb(checkPics[i], checkLabel + i);
        checkLabel = 0;
        return;
    }
    if (!shotLabel) return;
    for (us = 0; us < 1000000 && (u16)(GX_GetDrawSync() - shotToken) >= 0x8000u; us += 250) usleep(250);
    {
        extern int plat_vi_black_shown(void);
        dumpBlack = plat_vi_black_shown();
    }
    plat_gfx_dump_xfb((const unsigned char *)shotXfb, shotLabel);
    dumpBlack = 0;
    shotLabel = 0;
}
#endif

/* Test builds: the frame just copied to `xfb` may be due for a screenshot. */
static void note_shot(void *xfb) {
#ifdef N64RT_SCREENSHOTS
    /* Dumped by the platform's own thread (plat_gfx_take_shot): dumping is
       slow, and done on a game thread it changes the game's pacing. */
    extern unsigned int plat_test_shot_due(void);
    unsigned int label = plat_test_shot_due();
    if (label) {
        shotToken = (u16)(lastToken + 1); /* show_when_copied's, next */
        shotXfb = xfb;
        shotLabel = label;
    }
#else
    (void)xfb;
#endif
}

/* The copies that clear colour and depth for the next frame need both writes
   enabled regardless of what the last draw left behind. */
static void ready_to_clear(int lines) {
    GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetAlphaUpdate(GX_TRUE); /* the clear sets alpha 255 (see efbAlpha) */
    GX_SetScissor(0, 0, gfxMode->fbWidth, lines);
}

/* Smooth 240p: the picture of drawnH lines into a texture (clearing them),
   and back at half the height. A line's centre falls between two of the
   texture's, so the filter takes half of each. */
static void squeeze_picture(void) {
    GXRModeObj *rm = gfxMode;
    PlatDrawState st;
    PlatVtx v[6];
    int i;
    GX_SetCopyFilter(GX_FALSE, rm->sample_pattern, GX_FALSE, rm->vfilter);
    GX_SetTexCopySrc(0, 0, rm->fbWidth, (u16)drawnH);
    GX_SetTexCopyDst(rm->fbWidth, (u16)drawnH, GX_TF_RGBA8, GX_FALSE);
    GX_CopyTex(textures[smoothTex].data, GX_TRUE);
    GX_PixModeSync();
    GX_InvalidateTexAll();
    GX_SetCopyFilter(rm->aa, rm->sample_pattern, GX_TRUE, rm->vfilter);

    memset(&st, 0, sizeof(st));
    st.tex_id = smoothTex;
    st.tex_linear = 1;
    st.wrap_s = st.wrap_t = PLAT_WRAP_CLAMP;
    st.combine_hi = 0xFFFFFF; /* G_CC_DECALRGBA: the texture alone */
    st.combine_lo = 0xFFFCF279;
    st.ortho = 1;
    memset(v, 0, sizeof(v));
    for (i = 0; i < 6; i++) {
        int right = i == 1 || i == 2 || i == 4, below = i == 2 || i == 4 || i == 5;
        v[i].x = right ? 1.0f : -1.0f;
        v[i].y = below ? -1.0f : 1.0f;
        v[i].w = 1.0f;
        v[i].s = right ? 1.0f : 0.0f;
        v[i].t = below ? 1.0f : 0.0f;
        v[i].r = v[i].g = v[i].b = v[i].a = 255;
    }
    set_viewport(0, 0, rm->fbWidth, rm->efbHeight);
    plat_gfx_draw(&st, v, 6);
    if (viewport[2] != 0.0f) plat_gfx_viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
}

static void copy_efb(void *xfb) {
    gx_writer();
    gpuSent++;
    ready_to_clear(drawnH);
    if (drawnH != gfxMode->efbHeight && smoothTex != 0) {
        squeeze_picture();
        ready_to_clear(drawnH);
    }
    GX_CopyDisp(xfb, GX_TRUE);
    if (efbAlphaWanted && !efbAlpha) {
        efbAlpha = 1;
        set_pixel_format();
        plat_report("n64rt gfx: frame buffer switched to RGBA6 (alpha marks for drawing into the depth buffer)");
    } else if (efbAlpha) {
        GX_SetAlphaUpdate(GX_FALSE);
    }
}

/* ---- in-between frames: more display buffers and a queue ---- */

/* With in-between frames, each game frame becomes two or three pictures
   shown on successive retraces: the in-between ones first, then the game's
   own. They are copied to buffers from a pool, and all but the first wait in
   a queue that the platform's thread works through at each retrace
   (plat_gfx_retrace). A buffer is reused only once it is neither on screen
   nor about to be. */
#define POOL 5
static void *pool[POOL];
static int poolCount;
static void *queue[POOL];
static int queueCount;
static void *volatile onScreen, *volatile nextShown; /* scanned out now; set to show at the next retrace */
static volatile u32 nextShownAt; /* viCount when nextShown was set */
/* Retraces counted in the video interrupt itself, before it loads the
   buffer set to show next: a buffer set at count N is scanned out from
   count N + 1 on. */
static volatile u32 viCount;
static void vi_count(u32 n) {
    (void)n;
    viCount++;
}
void plat_gfx_count_retraces(void) { VIDEO_SetPreRetraceCallback(vi_count); }
static void *lastReal;                               /* the game's own latest frame */
static unsigned int retraces;
static unsigned int shownCount; /* different pictures that reached the TV */
int plat_test_shot_mid; /* settings line fps=60-mid (1) or fps=60-check (2), for tests */

/* A finished frame is shown only once the GPU has copied it to its display
   buffer: the copy is queued behind the frame's drawing, and when the GPU
   is behind (Perfect Dark's cutscenes on the Wii) a buffer shown at once
   still held an older frame at the retrace, which flickered back and
   forth. Dolphin's GPU is never that far behind. The copy is followed by a
   draw-sync token; its interrupt (copy_done_cb) puts the frame up. One
   frame waits at most: the next one waits for it (wait_pending). */
static volatile int pendValid;
static volatile u16 pendToken;
static u16 lastToken;
static void *pendFirst, *pendQueue[POOL];
static int pendCount;

static volatile int pendOld; /* that frame is for the video mode before a change: not shown */

#ifdef N64RT_SCREENSHOTS
/* Script line "stamp": each picture carries its number in its top lines, for a
   recording of the in-between pictures (Dolphin's frame dump; tools/framedump.py):
   the test frame times 4, plus which in-between picture it is (0: the game's
   own). White, black, white, then 24 bits, 16 dots and 8 lines each. */
int plat_test_stamp;
static struct {
    void *fb;
    unsigned int id;
} stampIds[8];
static void stamp_note(void *fb, unsigned int id) {
    int i;
    for (i = 0; i < 7 && stampIds[i].fb != NULL && stampIds[i].fb != fb; i++)
        ;
    stampIds[i].fb = fb;
    stampIds[i].id = id;
}
static void stamp_draw(void *fb) {
    int i, bit, x, y;
    if (!plat_test_stamp) return;
    for (i = 0; i < 8 && stampIds[i].fb != fb; i++)
        ;
    if (i == 8) return;
    for (bit = 0; bit < 27; bit++) {
        int on = bit < 3 ? bit != 1 : stampIds[i].id >> (26 - bit) & 1;
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++)
                ((volatile u32 *)fb)[y * (wii_rmode->fbWidth / 2) + 40 + bit * 8 + x] = on ? 0xEB80EB80u : 0x10801080u;
    }
}
#else
#define stamp_draw(fb) ((void)0)
#endif

static void show_pending(void) {
    extern volatile int plat_menu_showing;
    int i;
    pendValid = 0;
    if (plat_menu_showing || pendOld) return;
    nextShown = pendFirst;
    nextShownAt = viCount;
    stamp_draw(pendFirst);
    VIDEO_SetNextFramebuffer(pendFirst);
    VIDEO_Flush();
    for (i = 0; i < pendCount; i++) queue[queueCount++] = pendQueue[i];
}

volatile unsigned int plat_gpu_behind_us;
unsigned int plat_gpu_wait_us;
static volatile unsigned int sentAt; /* the last frame's copy queued */
unsigned int plat_time_us(void) { return (unsigned int)(gettime() * 8 / 486); /* 60.75 MHz */ }

static void copy_done_cb(u16 token) {
    if (token == lastToken) plat_gpu_behind_us += plat_time_us() - sentAt;
    if (pendValid && token == pendToken) show_pending();
}

/* Queue the token after the copies, to show `first` (then `rest`) when the
   GPU gets there. */
static void show_when_copied(void *first, void *const *rest, int nRest) {
    u32 level;
    int i;
    _CPU_ISR_Disable(level);
    pendFirst = first;
    for (i = 0; i < nRest; i++) pendQueue[i] = rest[i];
    pendCount = nRest;
    pendOld = modePending;
    pendToken = ++lastToken;
    pendValid = 1;
    _CPU_ISR_Restore(level);
    sentAt = plat_time_us();
    GX_SetDrawSync(pendToken);
    GX_Flush();
}

/* Before a new frame's copy: the last one must be up first. */
static void wait_pending(void) {
    int us;
    unsigned int from = plat_time_us();
    plat_gpu_waiting++;
    for (us = 0; us < 500000 && pendValid; us += 100) usleep(100);
    plat_gpu_waiting--;
    if (pendValid) {
        /* The token never came (a GPU reset): show it anyway. */
        u32 level;
        _CPU_ISR_Disable(level);
        if (pendValid) show_pending();
        _CPU_ISR_Restore(level);
    }
    plat_gpu_wait_us += plat_time_us() - from;
}

/* Called by the platform once per retrace, right after it. */
void plat_gfx_retrace(void) {
    extern volatile int plat_menu_showing;
    u32 level;
    retraces++;
    _CPU_ISR_Disable(level);
    /* A buffer set after this retrace's interrupt (a copy that finished
       just now) is scanned out only from the next one. */
    if (nextShownAt != viCount && onScreen != nextShown) {
        onScreen = nextShown;
        shownCount++;
    }
    if (queueCount > 0 && !plat_menu_showing && onScreen == nextShown) {
        int i;
        nextShown = queue[0];
        nextShownAt = viCount;
        for (i = 1; i < queueCount; i++) queue[i - 1] = queue[i];
        queueCount--;
        stamp_draw(nextShown);
        VIDEO_SetNextFramebuffer(nextShown);
        VIDEO_Flush();
    }
    _CPU_ISR_Restore(level);
}

unsigned int plat_gfx_retrace_count(void) { return retraces; }
unsigned int plat_gfx_shown_count(void) { return shownCount; }

static int pool_ready(void) {
    if (poolCount == 0) {
        int i;
        pool[0] = wii_xfb[0];
        pool[1] = wii_xfb[1];
        for (i = 2; i < POOL; i++) {
            /* (full size, also when it starts in 240p: the menu can go to 480) */
            void *fb = SYS_AllocateFramebuffer(wii_rmode_full);
            if (fb == NULL) break;
            pool[i] = MEM_K0_TO_K1(fb);
        }
        poolCount = i;
        OSReport("n64rt: in-between frames: %d display buffers\n", poolCount);
    }
    return poolCount >= 4;
}

static void *pool_take(void *const *busy, int nBusy) {
    int i, j;
    for (i = 0; i < poolCount; i++) {
        for (j = 0; j < nBusy && busy[j] != pool[i]; j++) {
        }
        if (j == nBusy) return pool[i];
    }
    return NULL;
}

#ifdef N64RT_SCREENSHOTS
/* fps=60-check: a screenshot of frame F becomes four pictures, copied aside:
   F the first in-between picture, F + 1 the game's frame before it, F + 2 the
   one after it, F + 3 that one drawn again from the recording, which must
   come out the same (tools/fps60check.py). Only F when the frame has no
   in-between picture. */
static void check_copy(int i, void *xfb) {
    unsigned int size = VIDEO_GetFrameBufferSize(wii_rmode_full);
    if (checkPics[i] == NULL || xfb == NULL) return;
    DCInvalidateRange(MEM_K1_TO_K0(xfb), size);
    memcpy(checkPics[i], MEM_K1_TO_K0(xfb), size);
}
static unsigned int check_begin(void) {
    extern unsigned int plat_test_shot_due(void);
    unsigned int size = (VIDEO_GetFrameBufferSize(wii_rmode_full) + 31) & ~31u, label;
    int i;
    if (plat_test_shot_mid != 2 || checkLabel || (label = plat_test_shot_due()) == 0) return 0;
    for (i = 0; i < 4; i++)
        if (checkPics[i] == NULL) {
            unsigned char *m = (unsigned char *)plat_alloc_mem2(size + 32);
            if (m == NULL) m = (unsigned char *)SYS_AllocateFramebuffer(wii_rmode_full); /* Turok 2 fills MEM2 */
            if (m == NULL) {
                plat_log("n64rt: fps=60-check: no memory for the pictures");
                return 0;
            }
            checkPics[i] = (unsigned char *)(((u32)m + 31) & ~31u);
        }
    check_copy(1, lastReal);
    return label;
}
#endif

void plat_gfx_end_frame_interp(int wait, int mids, void (*draw_mid)(int k, int of)) {
    gx_writer();
    extern volatile int plat_menu_showing;
    void *busy[POOL + 2], *pics[POOL];
    int nBusy = 0, n = 0, k;
    u32 level;

#ifdef N64RT_HEAPCHECK
    plat_heap_check("end of frame (in-between)", 0, 0);
#endif
    if (!pool_ready()) {
        plat_gfx_end_frame(wait);
        return;
    }
    if (wait) gpu_wait("end of frame");
    wait_pending();
    frameCount++;
    forget_sent();
    if (mids > POOL - 3) mids = POOL - 3;
#ifdef N64RT_SCREENSHOTS
    unsigned int check = check_begin();
#endif

    /* A new frame replaces whatever the last one still had queued. */
    _CPU_ISR_Disable(level);
    queueCount = 0;
    busy[nBusy++] = onScreen;
    busy[nBusy++] = nextShown;
    _CPU_ISR_Restore(level);

    /* The game's own frame, already drawn. */
    pics[n] = pool_take(busy, nBusy);
    busy[nBusy++] = pics[n];
    keep_picture();
    copy_efb(pics[n]);
    lastReal = pics[n];
    n++;
    /* Then the in-between pictures, drawn again from the recording. */
    for (k = 1; k <= mids; k++) {
        pics[n] = pool_take(busy, nBusy);
        if (pics[n] == NULL) break;
        busy[nBusy++] = pics[n];
        draw_mid(k, mids + 1);
        copy_efb(pics[n]);
        n++;
    }
    /* Test builds can be told to take the first in-between picture instead. */
#ifdef N64RT_SCREENSHOTS
    {
        extern unsigned int plat_test_frame(void);
        for (k = 0; k < n; k++) stamp_note(pics[k], plat_test_frame() * 4 + k);
    }
    if (check) {
        if (n > 1) {
            draw_mid(1, 1);
            copy_efb(MEM_K0_TO_K1(checkPics[3]));
        }
        gpu_wait("fps=60-check");
        check_copy(0, pics[n > 1 ? 1 : 0]);
        check_copy(2, pics[0]);
        DCInvalidateRange(checkPics[3], VIDEO_GetFrameBufferSize(wii_rmode_full));
        if (n == 1) plat_log("n64rt: fps=60-check: frame %u has no in-between picture", check);
        checkCount = n > 1 ? 4 : 1;
        checkLabel = check;
    }
#endif
    if (plat_test_shot_mid != 2) note_shot(plat_test_shot_mid && n > 1 ? pics[1] : pics[0]);

    /* Show the earliest in-between picture first, the game's own last. */
    {
        void *rest[POOL];
        int nRest = 0;
        for (k = 2; k < n; k++) rest[nRest++] = pics[k];
        if (n > 1) rest[nRest++] = pics[0];
#ifdef N64RT_SCREENSHOTS
        /* Dolphin's frame dump keeps one picture of every two retraces, always
           the same one of a pair: only the in-between ones then, each until
           the next frame's. */
        if (n > 1 && plat_test_stamp) nRest--;
#endif
        show_when_copied(n > 1 ? pics[1] : pics[0], rest, nRest);
    }
    if (modePending) {
        modePending = 0;
        apply_mode();
    }
    (void)plat_menu_showing;
}

/* A display buffer to copy the next frame into: neither the one the TV
   scans out nor the one set to show at the next retrace. With two buffers
   the frame used to go into the other one at once, but the TV still showed
   it until the next retrace: when the GPU was behind (Perfect Dark's
   cutscenes on the Wii), the copy landed while it was on screen, and the
   picture flickered between the new frame and the one before. The third
   buffer (plat_wii.c) avoids the wait; without it, wait for the retrace. */
static void *free_xfb(void) {
    int i, us;
    for (us = 0; us < 100000; us += 100) {
        void *a, *b;
        u32 level;
        _CPU_ISR_Disable(level);
        a = onScreen;
        b = nextShown;
        _CPU_ISR_Restore(level);
        for (i = 0; i < 3; i++)
            if (wii_xfb[i] != NULL && wii_xfb[i] != a && wii_xfb[i] != b) return wii_xfb[i];
        usleep(100);
    }
    return lastReal == wii_xfb[0] ? wii_xfb[1] : wii_xfb[0]; /* no retrace for 0.1 s */
}

void plat_gfx_end_frame(int wait) {
    gx_writer();
    {
        /* How often the GPU's queue filled up (the drawing thread paused). */
        static unsigned int toldOverflows;
        unsigned int o = GX_GetOverflowCount();
        if (o != toldOverflows && frameCount % 300 == 0) {
            plat_log("n64rt gfx: frame %u: GPU queue full %u times, %u waits for a paused GX thread", frameCount, o,
                     gxWriterWaits);
            toldOverflows = o;
        }
    }
#ifdef N64RT_HEAPCHECK
    plat_heap_check("end of frame", 0, 0);
#endif
    if (wait) gpu_wait("end of frame");
    wait_pending();
    frameCount++;
    forget_sent();

    {
        void *fb = free_xfb();
        keep_picture();
        copy_efb(fb);
        note_shot(fb);
        lastReal = fb;
#ifdef N64RT_SCREENSHOTS
        {
            extern unsigned int plat_test_frame(void);
            stamp_note(fb, plat_test_frame() * 4);
        }
#endif
        {
            u32 level;
            _CPU_ISR_Disable(level);
            queueCount = 0;
            _CPU_ISR_Restore(level);
        }
        /* While the settings menu shows, a game thread can still finish a
           frame: the menu stays on screen (show_pending). */
        show_when_copied(fb, NULL, 0);
    }
    if (modePending) {
        modePending = 0;
        apply_mode();
    }
}

int plat_gfx_keep_frame(void) {
    if (lastReal == NULL) return 0;
    note_shot(lastReal);
#ifdef N64RT_SCREENSHOTS
    if (shotLabel) shotToken = lastToken; /* copied already */
#endif
    return 1;
}

/* The display buffer holding the game's latest frame. */
void *plat_gfx_last_xfb(void) { return lastReal ? lastReal : wii_xfb[0]; }

/* The frame on screen, as the game would find it in its own framebuffer:
   w x h RGBA5551 pixels (the game's framebuffer size), row stride in
   pixels. For games that read their last frame with the CPU (Perfect
   Dark's menu background blurs it); the port never writes its frames to
   N64 memory. Read from the display buffer (YUV), which keeps the frame
   after the GPU's own buffer is cleared. */
static void read_shown(unsigned short *dst, int w, int h, int stride, int y0, int y1) {
    const unsigned char *xfb = plat_gfx_last_xfb();
    int fbw = gfxMode->fbWidth, efbh = drawnH, xfbh = gfxMode->xfbHeight;
    float sx = N64_W * scaleX / w, sy = N64_H * scaleY / h;
    int x, y;
    if (xfb == NULL || w <= 0 || h <= 0 || y0 < 0 || y1 > h) return;
    /* Its copy may still be queued behind drawing (see show_when_copied):
       wait for it to be shown. Only wait: this runs on a game thread
       (Perfect Dark's menu background, Banjo-Kazooie's pause), and a GPU
       command sent from here (gpu_wait's) could land in the middle of a
       triangle the drawing thread is sending. */
    {
        int us;
        for (us = 0; us < 1000000 && pendValid; us += 250) usleep(250);
    }
    for (y = y0; y < y1; y++, dst += stride) {
        int ey = (int)(offY + (y + 0.5f) * sy);
        const unsigned char *row;
        if (ey < 0) ey = 0;
        if (ey >= efbh) ey = efbh - 1;
        row = xfb + (ey * xfbh / efbh) * fbw * 2;
        for (x = 0; x < w; x++) {
            int px = (int)(offX + (x + 0.5f) * sx), c, d, e, r, g, b;
            const unsigned char *p;
            if (px < 0) px = 0;
            if (px >= fbw) px = fbw - 1;
            p = row + (px & ~1) * 2; /* Y0 U Y1 V */
            c = p[(px & 1) ? 2 : 0] - 16;
            d = p[1] - 128;
            e = p[3] - 128;
            r = (298 * c + 409 * e + 128) >> 8;
            g = (298 * c - 100 * d - 208 * e + 128) >> 8;
            b = (298 * c + 516 * d + 128) >> 8;
            r = r < 0 ? 0 : (r > 255 ? 255 : r);
            g = g < 0 ? 0 : (g > 255 ? 255 : g);
            b = b < 0 ? 0 : (b > 255 ? 255 : b);
            dst[x] = (unsigned short)(((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | 1);
        }
        DCFlushRange(dst, (unsigned int)w * 2);
    }
}

void plat_gfx_read_shown(unsigned short *dst, int w, int h, int stride) {
    read_shown(dst, w, h, stride, 0, h);
}

void plat_gfx_read_shown_row(unsigned short *dst, int w, int h, int y) {
    read_shown(dst, w, h, w, y, y + 1);
}

/* Memory set aside for good from MEM2 (32-byte aligned), or NULL. */
void *plat_alloc_mem2(unsigned int size) {
    u32 lo = ((u32)SYS_GetArena2Lo() + 31) & ~31u, hi = (u32)SYS_GetArena2Hi();
    if (lo + size < lo || lo + size > hi) return NULL;
    SYS_SetArena2Lo((void *)(lo + size));
    return (void *)lo;
}
