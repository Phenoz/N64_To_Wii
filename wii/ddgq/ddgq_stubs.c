/* Donald Duck: Goin' Quackers on the n64rt runtime: the start-up the N64's
   boot code did, and the pieces the decomp has as MIPS assembly or that the
   runtime replaces. NOTES.md has the plan this implements. */
#include <ultra64.h>
#include <string.h>
#include "plat.h"

/* libultra's boot variables (ddgq.ld). */
u32 ddgq_cart_base = 0xB0000000u;
s32 ddgq_reset_type = 0;
u32 ddgq_nmi_buffer[16];

extern void boot_main(void);
extern u64 gClockRate;

/* The cartridge's three program segments (the decomp's config/us.json). The
   boot loader copied the first; the game loads the other two itself
   (program_thread, load_support_image), over memory it has filled with 0xCC
   just before (region_init), and "support" again before each level. */
static const struct { u32 rom, ram, end; } segments[] = {
    { 0x00001000u, 0x80000400u, 0x8001D1F0u },
    { 0x0001DDF0u, 0x80026D80u, 0x800C9AA0u },
    { 0x000C0B10u, 0x800F2900u, 0x800FDDF0u },
};
/* Below this the Wii keeps its exception vectors and system globals. */
#define RAM_LO 0x80004000u

/* The game's variables with initial values are the Wii build's (their
   function addresses are the Wii's), at their N64 addresses. They go into
   the copy of the cartridge in memory, in place of the N64's: the game's own
   loads then bring them back. What the decomp has no C for (alignment, the
   flare textures, the microcode) stays the cartridge's. */
extern const struct { unsigned int addr, size; } ddgq_data[]; /* gen_data.py */

void ddgq_entry(void *arg) {
    u32 i, n = 0;
    unsigned int s;
    (void)arg;
    for (i = 0; ddgq_data[i].size != 0; i++) {
        for (s = 0; s < 3; s++) {
            u32 a = ddgq_data[i].addr, size = ddgq_data[i].size;
            if (a < segments[s].ram || a + size > segments[s].end) continue;
            memcpy((u8 *)plat_rom + segments[s].rom + (a - segments[s].ram), (void *)a, size);
            n += size;
        }
    }
    /* The boot segment, as the N64's boot loader left it. */
    memcpy((void *)RAM_LO, plat_rom + segments[0].rom + (RAM_LO - segments[0].ram), segments[0].end - RAM_LO);
    /* osInitialize's: the CPU counter runs at 3/4 of the bus clock. The
       runtime's osInitialize leaves the game's variable alone. */
    gClockRate = gClockRate * 3 / 4;
    plat_log("ddgq: %u bytes of initial data are the Wii build's", (unsigned)n);
    boot_main();
}

/* The matrix products (matching/asm/scene/matrix_vector.s): a basis is three
   columns; sums in the original's order, X*x + Y*y first, then Z*z. Inputs
   are read before the output is written: they may be the same vector. */
typedef struct { f32 v[3]; } Vec;
#define DOT(b, r, x, y, z) (((b)[0][r] * (x) + (b)[1][r] * (y)) + (b)[2][r] * (z))

void matrix_vector(Vec *out, const f32 basis[3][3], const Vec *in) {
    f32 x = in->v[0], y = in->v[1], z = in->v[2];
    f32 a = DOT(basis, 0, x, y, z), b = DOT(basis, 1, x, y, z), c = DOT(basis, 2, x, y, z);
    out->v[0] = a;
    out->v[1] = b;
    out->v[2] = c;
}
void matrix_vector_in_place(Vec *out, const f32 basis[3][3]) { matrix_vector(out, basis, out); }
void matrix_product(f32 out[3][3], const f32 basis[3][3], const f32 in[3][3]) {
    int i;
    for (i = 0; i < 3; i++) matrix_vector((Vec *)out[i], basis, (const Vec *)in[i]);
}
void matrix_affine(Vec *out, const f32 basis[3][3], const Vec *in, const Vec *t) {
    f32 x = in->v[0], y = in->v[1], z = in->v[2];
    f32 a = DOT(basis, 0, x, y, z) + t->v[0], b = DOT(basis, 1, x, y, z) + t->v[1], c = DOT(basis, 2, x, y, z) + t->v[2];
    out->v[0] = a;
    out->v[1] = b;
    out->v[2] = c;
}
/* The camera's: X and Z the other way round; the point goes to row 3. */
void matrix_view_point(f32 out[4][4], const f32 basis[3][3], const Vec *in, const Vec *t) {
    Vec r;
    matrix_affine(&r, basis, in, t);
    out[3][0] = -r.v[0];
    out[3][1] = r.v[1];
    out[3][2] = -r.v[2];
}
void matrix_view_basis(f32 out[4][4], const f32 basis[3][3], const f32 in[3][3]) {
    int i;
    for (i = 0; i < 3; i++) {
        Vec r;
        matrix_vector(&r, basis, (const Vec *)in[i]);
        out[i][0] = -r.v[0];
        out[i][1] = r.v[1];
        out[i][2] = -r.v[2];
    }
}

/* matching/asm/resources/yay0_decode.s */
void yay0_decode(const u8 *src, u8 *dst) {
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

/* The game's traps (a failed check, a full pool): it cannot go on. */
void debug_break(void) { plat_fatal("Donald Duck stopped at one of its own checks (called from %p)", __builtin_return_address(0)); }
void resource_invalid_width(void) { plat_fatal("Donald Duck: damaged resource"); }
void os_halt(void) { plat_fatal("Donald Duck stopped itself"); }
void os_assert_failed(const char *what, const char *file, s32 line) { plat_fatal("%s, %s:%d", what, file, (int)line); }

/* What the runtime has no name for. */
void os_initialize(void) { osInitialize(); }
void os_clear_tlb(void) {}
s32 os_motor_start(OSPfs *pfs) { return __osMotorAccess(pfs, 1); }
s32 os_motor_stop(OSPfs *pfs) { return __osMotorAccess(pfs, 0); }
/* The synthesizer is the runtime's: only the output rate matters to it. */
void audio_create_synth(ALGlobals *synth, ALSynConfig *config) { alInit(synth, config); }
/* The game sets one of its reverbs through these (audio_apply_effect). */
extern void n64rt_audio_fx_param(int id, s32 v);
void *audio_get_effect(void *synth, s16 bus, s16 index) { (void)bus; (void)index; return synth; }
s32 audio_set_effect_param(void *synth, void *fx, s16 param, void *value) {
    (void)synth; (void)fx;
    n64rt_audio_fx_param(param, *(s32 *)value);
    return 0;
}
/* A reset of the controllers: nothing to do but report what is plugged in. */
s32 osContReset(OSMesgQueue *mq, OSContStatus *status) {
    (void)mq;
    osContGetQuery(status);
    return 0;
}

/* ---- Pictures painted by the processor -------------------------------- */

/* The start-up notices, the Controller Pak menus, the title before the first
   demo and the loading screen are painted by the processor in the frame
   buffer the TV is showing; the N64 shows each stroke at once. On the Wii
   only what the GPU draws is seen: the buffer is drawn from memory
   (n64rt_show_memory_frame) when the game shows it with no display task
   since the last picture, and again wherever it writes the data cache back,
   which it does after each piece it paints. A display task ends that. */
extern void n64rt_show_memory_frame(void *fb, int w, int h);
extern void n64rt_gfx_vi_size(int w, int h);
extern s32 gFrameWidth, gFrameHeight;
extern u16 *gPakPixels;
static void *volatile painted; /* the buffer on show, if the processor paints it */
static volatile int taskRan;

static void show_painted(void) {
    if (painted == NULL) return;
    if (painted == (void *)gPakPixels) n64rt_show_memory_frame(painted, 640, 480); /* the Controller Pak menu's own */
    else n64rt_show_memory_frame(painted, gFrameWidth, gFrameHeight);
}
void ddgq_painted(void) {
#ifdef DDGQ_TRACE_PAINT
    static unsigned int n;
    if (painted != NULL && (n++ < 40 || n % 500 == 0)) plat_log("PAINT %u from %p thread %d", n, __builtin_return_address(0), (int)osGetThreadId(NULL));
#endif
    show_painted();
}
void ddgq_swap_buffer(void *fb) {
    if (taskRan) {
        taskRan = 0;
        painted = NULL;
        osViSwapBuffer(fb);
    } else {
        painted = fb;
        show_painted();
    }
}
/* The runtime's hook before each display task: the frame has the size the
   game's video mode shows (300x224 or 400x300). */
void n64rt_gfx_task_start(OSTask *task) {
    (void)task;
    taskRan = 1;
    painted = NULL;
    n64rt_gfx_vi_size(gFrameWidth, gFrameHeight);
}

/* ---- The recorded demos' speed ----------------------------------------- */

/* A demo holds the pad and the length of each step as recorded on an N64 at
   20 to 30 pictures a second, and nothing but the drawing held the playback
   to that: on the Wii it ran at 60. Each step now lasts as long as it did.
   (Normal play measures the time itself, whatever the rate.) */
void ddgq_wait_step(s32 ms) {
    static unsigned int due;
    unsigned int now = plat_time_us();
    int left;
    due += (unsigned int)ms * 1000u;
    left = (int)(due - now);
    if (left > 250000 || left < -100000) { /* a demo's start, or after a load */
        due = now;
        return;
    }
    if (left > 0) plat_sleep_us((unsigned int)left);
}

/* Most of the game goes by the time each step took (gGameClock.step), but a
   few things move once per picture: the waves on water and in the sky, the
   lens flare's pulse, the mirror's turning, and how long ago a button of the
   stick-inversion code was pressed. The N64 drew 20 to 30 pictures a second,
   the Wii 60: above 30 they go on as at 30. ddgq_frames counts pictures at
   that rate (with a fraction), ddgq_frame_due says whether this one counts.
   In a demo every step does, as recorded. */
int ddgq_frame_due = 1;
float ddgq_frames;
void ddgq_clock_tick(int step, int demo) {
    static int owed;
    extern struct { u32 frame; } gGameClock;
    if (gGameClock.frame <= 2) { /* a level's start: game_clock_reset */
        ddgq_frames = (float)gGameClock.frame - 1.0f;
        owed = 0;
    }
    if (demo || step >= 33) {
        ddgq_frame_due = 1;
        ddgq_frames += 1.0f;
        owed = 0;
        return;
    }
    ddgq_frames += (float)step * (1.0f / 33.0f);
    owed += step;
    ddgq_frame_due = owed >= 33;
    if (ddgq_frame_due) owed -= 33;
}

/* A test script changes one instruction of the original (poke): playback_mode
   answers 1, the game's own mode of fixed 50 ms steps, or random_seed stores
   0. Then both sides play a scripted game step by step alike. The port does
   not run that code, so it looks for the same poke (tests/README.md). */
int ddgq_test_poked(unsigned int address, unsigned int instruction) {
#ifdef N64RT_SCREENSHOTS
    return *(volatile unsigned int *)address == instruction;
#else
    (void)address; (void)instruction;
    return 0;
#endif
}
