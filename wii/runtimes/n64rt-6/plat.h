/*
 * n64rt platform interface.
 *
 * The N64-side code (compiled against the N64 SDK headers) and the Wii-side
 * platform code (compiled against libogc) cannot share headers: both define
 * u8/u32/etc. with different underlying types. This header is the only thing
 * they have in common, so it uses plain C types only.
 */
#ifndef N64RT_PLAT_H
#define N64RT_PLAT_H

/* ---- provided by the platform (plat_wii.c) ---- */

/* printf-style log line; goes to the debug port (and console before video). */
void plat_log(const char *fmt, ...);
/* Test builds: a log line for the SD card's test-run.log (plat_wii.c). */
void plat_test_sdlog(const char *line, int flush);
/* Log and halt. */
void plat_fatal(const char *fmt, ...);

/* The cartridge ROM image (big-endian .z64). */
extern const unsigned char *plat_rom;
extern unsigned int plat_rom_size;

/* Battery-backed cartridge memory, kept in a file next to the ROM (same
   layout as an emulator's .sra file). plat_save_load fills `buf` and returns
   how many bytes the file held (0 if there is none yet). plat_save_store
   writes `size` bytes at `offset`, creating a `total`-byte file if needed. */
unsigned int plat_save_load(void *buf, unsigned int size);
void plat_save_store(const void *all, unsigned int total, unsigned int offset, unsigned int size);
/* The same for other files next to the ROM, by extension (".mpk": the
   Controller Pak image). */
unsigned int plat_file_load(const char *ext, void *buf, unsigned int size);
void plat_file_store(const char *ext, const void *all, unsigned int total, unsigned int offset, unsigned int size);
/* Test builds with a pak: the pak's bytes lo..hi as "PAKDUMP" log lines
   (run-tests.sh rebuilds the pak a run ended with from them). */
void plat_pak_dump(const unsigned char *pak, unsigned int lo, unsigned int hi);
/* A free-running count at the N64 CPU count register's rate (46.875 MHz). */
unsigned int plat_count(void);
/* The same clock as plat_count (N64 CPU count rate, 46.875 MHz), 64 bits. */
unsigned long long plat_time(void);
/* Blocks the calling thread for at least `us` microseconds. */
void plat_sleep_us(unsigned int us);
/* Test builds: nonzero while a test fast-forwards to its first screenshot
   (script line "fastforward"): 1 display tasks are not drawn, 2 they are. */
extern volatile int n64rt_fast_forward;
/* Nonzero while a thread waits for the GPU (gfx_gx.c). */
extern volatile int plat_gpu_waiting;
/* Whether a Controller Pak is plugged into controller `channel` (0-3). */
int plat_pak_present(int channel);
/* Whether a Rumble Pak is plugged into controller `channel` (0-3), and
   switching its motor on or off. A controller has one or the other (or
   none), as on the N64: the settings menu's "Rumble" decides. */
int plat_rumble_present(int channel);
void plat_rumble(int channel, int on);
void plat_rumble_used(void); /* the game looks for a Rumble Pak: the menu offers it */
/* osViBlack: the video output black (on) or showing the frames again. The
   frames themselves are kept (a game may still read the one on screen). */
void plat_vi_black(int on);
/* Set by contpak.c: this game saves to a Controller Pak (in controller 1). */
extern int n64rt_contpak_linked;

/* Controller state, already translated to N64 conventions. */
typedef struct {
    int connected;
    unsigned short buttons; /* N64 button bits (A=0x8000, B=0x4000, ...) */
    signed char stick_x;    /* roughly -80..80 */
    signed char stick_y;
} PlatPad;
void plat_read_pads(PlatPad pads[4]);

/* ---- graphics backend (gfx_gx.c) ---- */

/* Vertex in N64 clip space (x,y in -w..w, z in -w..w), texture coordinates
   normalised so 0..1 spans the texture. */
typedef struct {
    float x, y, z, w;
    float s, t;
    unsigned char r, g, b, a;
} PlatVtx;

enum { PLAT_WRAP_REPEAT, PLAT_WRAP_CLAMP, PLAT_WRAP_MIRROR };
enum { PLAT_ZMARK_NONE, PLAT_ZMARK, PLAT_ZMASKED, PLAT_ZFAR };

typedef struct {
    unsigned int tex_id; /* 0 = untextured */
    int tex_linear;
    /* tex_id is mipmapped (plat_gfx_tex_mip) with this many levels past the
       first: positive = blend the two nearest, negative = take the nearest. */
    int tex_mip;
    int wrap_s, wrap_t;
    /* The combiner's second texture (TEXEL1: the next tile), 0 = none, in
       which case TEXEL1 reads the first texture. Its coordinates are
       tex1_scale * (first texture's) + tex1_offset, per axis. */
    unsigned int tex1_id;
    int wrap1_s, wrap1_t;
    float tex1_scale[2], tex1_offset[2];
    /* tex_id is the picture drawn so far (plat_gfx_screen_tex); 2 = drawn on
       since it was last copied: copy it again before this draw. */
    int tex_screen;

    /* Raw N64 colour combiner words (G_SETCOMBINE w0 & 0xFFFFFF, w1). */
    unsigned int combine_hi, combine_lo;
    int two_cycle;
    unsigned char prim[4], env[4];
    int prim_lod;   /* PRIM_LOD_FRAC (0-255), 0 when the combiner does not read it */

    int blend;      /* 1 = src-alpha blending */
    int alpha_test; /* 1 = discard below alpha_ref */
    int alpha_ref;
    int z_test, z_write;
    /* A decal, drawn over the surface it lies on: how far apart the two may
       be, 1 + the power of two in steps of 2^-14 of z/w (gfx_f3dex2.c,
       decal_reach); 0 = not a decal. */
    int z_decal;
    /* Drawing into the depth buffer (the game points the colour image at
       it): PLAT_ZMARK marks the pixels where the triangles pass the depth
       test instead of drawing them, and the draws after that are
       PLAT_ZMASKED, shown only where nothing was marked. Pilotwings 64's
       shadows: a column's back faces go into the depth buffer as colour 0
       (nearest), and its front faces then show only where the column goes
       through the ground. PLAT_ZFAR sets the depth where drawn to the
       farthest and draws nothing: a depth clear in the middle of a frame. */
    int zmark;
    /* 1 = mix fog_color in by vertex alpha after the combiner, 2 = by its own
       alpha (fog_color[3], 0 otherwise). */
    int fog;
    unsigned char fog_color[4];

    /* 1 = every vertex has the same w: draw with an orthographic projection.
       0 = perspective, with N64 clip z = persp_a * w + persp_b. */
    int ortho;
    float persp_a, persp_b;
    /* 1 = the part of a surface nearer than the near plane, under a microcode
       that does not clip there: perspective, its depth all at the plane. */
    int at_near;
    /* 1 = the whole primitive at one depth, z_at (N64 clip z over w, -1
       near to 1 far), measured as a perspective picture's depths are: the
       RDP's primitive depth (G_ZS_PRIM). */
    int z_fixed;
    float z_at;
} PlatDrawState;

void plat_gfx_init(void);
/* The N64 frame's size in pixels (320x240 unless the game draws a larger
   one); it is shown across the whole picture. */
void plat_gfx_set_screen(int w, int h);
/* Viewport and scissor in N64 framebuffer pixels. */
void plat_gfx_viewport(float x, float y, float w, float h);
void plat_gfx_scissor(int x0, int y0, int x1, int y1);
/* Create a texture from w*h RGBA8 pixels; returns a non-zero id. */
unsigned int plat_gfx_tex_create(const unsigned char *rgba, int w, int h);
void plat_gfx_tex_destroy(unsigned int id);
/* One mipmapped texture from textures each half the size of the last (ids[0]
   the largest, n levels), 0 if it cannot be made. Kept while all its levels
   are: destroying one destroys it. */
unsigned int plat_gfx_tex_mip(const unsigned int *ids, int n);
/* The same with a grain (the N64's detail mode) mixed over the first level
   where it is drawn larger than life. The grain's coordinates are
   scale * (the texture's) + offset, both normalised. */
typedef struct {
    unsigned int id;
    float scale[2], offset[2];
    int wrap_s, wrap_t;           /* the grain's */
    int tex_wrap_s, tex_wrap_t;   /* the texture's */
    float least; /* the texture's least share of the mix, 0..1 */
} PlatGrain;
unsigned int plat_gfx_tex_grain(const unsigned int *ids, int n, const PlatGrain *grain);
/* The texture that a draw with tex_screen reads the picture drawn so far
   from, 0 if there is no memory for it; with last, the last frame's picture
   (black until the frame after the first call). It spans *w x *h N64 pixels,
   its first texel at N64 pixel (-*x0, -*y0). */
unsigned int plat_gfx_screen_tex(int last, float *w, float *h, float *x0, float *y0);
/* Ask for the last frame's picture; 1 if the texture holds it already. */
int plat_gfx_last_ready(void);
/* Draw nverts/3 triangles. */
void plat_gfx_draw(const PlatDrawState *state, const PlatVtx *verts, int nverts);
/* Present the frame and clear colour + depth for the next one. */
void plat_gfx_end_frame(int wait);
/* A frame with nothing drawn in it: the last one stays on screen. Returns 0
   if there is none yet. */
int plat_gfx_keep_frame(void);
/* Microseconds, for the log's "time" lines; how long the GPU was still
   busy with the last frames after the CPU had sent them, summed. */
unsigned int plat_time_us(void);
extern volatile unsigned int plat_gpu_behind_us;
extern unsigned int plat_gpu_wait_us; /* waiting for it at a frame's end */
/* Reads the picture drawn so far (N64 screen coordinates 0..w-1, 0..h-1)
   back into memory as N64 16-bit RGBA (5551, big-endian), `stride` pixels
   per row. Waits for the GPU. */
void plat_gfx_read_back(unsigned short *dst, int w, int h, int stride);
/* Depth of the drawn frame at an N64 pixel, 0 near to 1 far; see gfx_gx.c. */
float plat_gfx_peek_depth(int x, int y);
/* Where a game thread last stopped running, for hang reports (see plat_wii.c). */
int plat_thread_where(void *plat, unsigned int *pc, unsigned int *lr);
/* The frame on screen as RGBA5551, w x h, for games that read it; see gfx_gx.c. */
void plat_gfx_read_shown(unsigned short *dst, int w, int h, int stride);
/* Only its row y of h, into dst (w pixels). */
void plat_gfx_read_shown_row(unsigned short *dst, int w, int h, int y);
/* The same, followed by `mids` in-between pictures drawn by draw_mid(k, mids
   + 1) for k = 1..mids, shown on the retraces before the frame itself. */
void plat_gfx_end_frame_interp(int wait, int mids, void (*draw_mid)(int k, int of));
/* Retraces so far (counted by plat_gfx_retrace, which the platform calls at
   each one). */
unsigned int plat_gfx_retrace_count(void);
/* Different pictures that have reached the TV, in-between ones too. */
unsigned int plat_gfx_shown_count(void);
void plat_gfx_retrace(void);
/* Memory set aside for good, outside the game's address range; NULL if none. */
void *plat_alloc_mem2(unsigned int size);
/* Append a line to the diagnostic log file next to the ROM (n64rt-log.txt),
   for problems that only show up on real hardware. */
void plat_report(const char *fmt, ...);

/* ---- threads (used by the libultra layer; NuSystem games need none) ---- */

/* Priorities run 0 (idle) to 90; higher preempts lower. The platform's own
   retrace and audio threads sit above all of them. */
void *plat_thread_start(void (*entry)(void *), void *arg, int prio);
void *plat_thread_self(void);
void plat_thread_set_prio(void *thread, int prio);
void plat_thread_stop_self(void);
/* Stop another thread until plat_thread_resume (libultra's osStopThread). */
void plat_thread_suspend(void *thread);
void plat_thread_resume(void *thread);
void plat_thread_yield(void);
/* A short critical section against every other thread and interrupt. */
unsigned int plat_lock(void);
void plat_unlock(unsigned int state);
/* Set while a game thread draws a display task: the platform's own thread
   (the retrace, the test screenshots) then sends the GPU nothing, as the
   GPU's command stream takes one writer at a time (shim_libultra.c,
   copy_swapped_frame). */
extern volatile int plat_gfx_busy;
/* plat_lock's state when interrupts were on (the PowerPC's MSR[EE] bit):
   plat_unlock(PLAT_IRQS_ON) turns them on. */
#define PLAT_IRQS_ON 0x8000u
/* Wait queues: sleep is called with the lock held and returns with it held. */
void *plat_waitq_new(void);
void plat_waitq_sleep(void *q);
void plat_waitq_wake_all(void *q);

/* ---- provided by the N64 side, called by the platform ---- */

/* 1 if the runtime paces the game's logic (NuSystem games), so the settings
   menu can offer original or double speed; 0 if the game paces itself. */
extern const int n64rt_has_speed_setting;

/* Wii-only improvements a game can offer in the settings menu. The game
   declares the ones it supports (n64rt_game_options, a mask; none by default)
   and its decomp patch reads the current choice from these flags. */
#define N64RT_OPT_SMOOTH_SPLIT 1 /* split screen at the one-player frame rate */
#define N64RT_OPT_FAR_DRAW 2     /* scenery and objects drawn further away */
/* Not a menu option: the game reads only the d-pad, never the analog stick
   (Dr. Mario 64). Every stick then also presses the d-pad, and a Wii Remote's
   d-pad is the d-pad with a Nunchuk too (otherwise its C buttons). */
#define N64RT_OPT_DPAD_ONLY 4
/* Not a menu option: the game plays on the C buttons (Tony Hawk's Pro
   Skater: C-down ollie, C-up grind, C-left flip, C-right grab) and the d-pad
   (tricks, balance), so the controllers' standard layout has those on the
   main buttons (padInputs in plat_wii.c): A = A and C-down, B = B and C-left,
   X = C-right, Y = C-up; with a Nunchuk B = B and C-up, C = C-left, Z =
   C-right and the Remote's d-pad is the d-pad. */
#define N64RT_OPT_C_PLAY 8
extern const int n64rt_game_options;

/* Test builds: when a script frame is counted. 0 (the default): at every
   retrace where the game's step value changed. 1: at every controller read
   where it changed, as the reference player does; for games whose step value
   is a retrace count (Dr. Mario 64), so that retraces the game sleeps through
   (EEPROM writes) are not counted. The libultra layer calls plat_test_poll()
   at each controller read. */
extern const int n64rt_count_steps_at_poll;
void plat_test_poll(void);
extern volatile int n64rt_opt_smooth_split;
extern volatile int n64rt_opt_far_draw;
/* For every game: draw in-between pictures so a 30 (or 20) frames a second
   game shows 60 (settings.txt fps=60); see gfx_f3dex2.c. */
extern volatile int n64rt_opt_interp;
/* Zero the N64 RAM the game expects to start out clear. Call once, before
   n64rt_game_main. */
void n64rt_prepare_memory(void);
/* Runs the game's entry point; never returns. Call on its own thread. */
void n64rt_game_main(void);
/* Call once per vertical retrace (from a thread that preempts the game).
   stepBusy = 1 presents this retrace to the game as one where its previous
   logic step is still running (nothing new is drawn or started); alternating
   0 and 1 gives the N64's 30 steps a second. See shim_nusys.c. */
void n64rt_retrace(int stepBusy);
/* Fill `frames` stereo frames (left, right; 16-bit) of 32 kHz audio. Call from
   a thread that preempts the game, as the N64 audio thread does. */
void n64rt_audio_render(short *out, int frames);
int n64rt_audio_active_voices(void);
/* Panning for every voice: 0 stereo, 1 mono (centred), 2 headphones (pans
   halved toward the centre), as Diddy Kong Racing's audio options do. */
extern int n64rt_audio_pan_mode;
/* 0: no reverb; what the voices send to it is heard as it is, as in Rare's
   libultra with its effects switched off. */
extern int n64rt_audio_fx;
/* State of the game's random number generator. It changes exactly when the
   game runs a logic step, so counting its changes per retrace gives a clock
   that is the same on N64 and here regardless of loading times. Test scripts
   are timed in these steps. */
extern int n64rt_rand_state;

#endif
