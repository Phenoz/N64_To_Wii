/* BattleTanx on the n64rt runtime: the N64 image, the branches that make N64
   function addresses callable, and the few functions the decomp has only as
   MIPS assembly. NOTES.md has the plan this implements. */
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

/* The code segment as loaded on the N64 (ROM 0x1000 -> 0x80071000, code and
   initialised data), then the BSS up to the top of 4 MB of RAM. */
#define IMAGE_LO 0x80071000u
#define IMAGE_ROM 0x1000u
#define IMAGE_DATA_END 0x80147040u
#define IMAGE_HI 0x80400000u

/* N64 RAM below the code segment: the game clears 0x80000400-0x80070C00 and
   uses it as a heap and a frame buffer (initialize_runtime_buffers,
   scheduler_handle_retrace). On the Wii that is the system's own low memory,
   so the name points here instead. */
u8 bt1_lowmem[0x70C00] __asm__("D_80000400") __attribute__((aligned(64)));

/* libultra's boot variable at 0x8000030C (bt1.ld gives the game's name for it). */
s32 osResetType = 0;

/* gen_syms.py: every N64 function's address and its Wii function. */
extern const struct { unsigned int n64; void *wii; } n64rt_trampolines[];

/* boot_create_idle_thread: what the N64 entry point jumps to, after clearing
   the BSS. */
extern void bt1_boot(s32 arg) __asm__("func_800779CC");

void bt1_entry(void *arg) {
    unsigned int i, n = 0;
    (void)arg;
    memcpy((void *)IMAGE_LO, plat_rom + IMAGE_ROM, IMAGE_DATA_END - IMAGE_LO);
    memset((void *)IMAGE_DATA_END, 0, IMAGE_HI - IMAGE_DATA_END);
    /* A call through an N64 function address (a pointer kept in the game's
       data) runs a PowerPC branch to the Wii function. */
    for (i = 0; n64rt_trampolines[i].n64 != 0; i++, n++) {
        u32 *at = (u32 *)n64rt_trampolines[i].n64;
        s32 d = (s32)((u32)n64rt_trampolines[i].wii - n64rt_trampolines[i].n64);
        *at = 0x48000000u | ((u32)d & 0x03FFFFFCu);
    }
    sync_code(IMAGE_LO, IMAGE_DATA_END);
    plat_log("bt1: N64 image loaded, %u function addresses branch to the Wii build", n);
    bt1_boot(0);
}

/* src/boot and src/code/runtime assembly. */
u32 bt1_read_status_register(void) __asm__("func_800771F4");
u32 bt1_read_status_register(void) { return 0; }
void bt1_write_status_register(u32 v) __asm__("func_80077200");
void bt1_write_status_register(u32 v) { (void)v; }
/* Writes the N64's exception vectors: the Wii has its own. */
void bt1_install_exception_vectors(void) __asm__("func_80077110");
void bt1_install_exception_vectors(void) {}

/* libultra's bcopy and bzero (assembly in the decomp). */
void bt1_bcopy(const void *src, void *dst, int len) __asm__("func_801106A0");
void bt1_bcopy(const void *src, void *dst, int len) { memmove(dst, src, len); }
void bt1_bzero(void *dst, int len) __asm__("func_80110C00");
void bt1_bzero(void *dst, int len) { memset(dst, 0, len); }

/* libultra's alInit records its globals (the sound and sequence players use
   alGlobals->drvr); the runtime's does not, so BattleTanx's call comes here. */
ALGlobals *alGlobals;
void bt1_alInit(ALGlobals *g, ALSynConfig *c) __asm__("func_8011C1DC");
void bt1_alInit(ALGlobals *g, ALSynConfig *c) {
    if (alGlobals == NULL) alGlobals = g;
    alInit(g, c);
}
/* init_audio_synth's name for alHeapInit. */
void bt1_audio_heap_init(ALHeap *hp, u8 *base, s32 len) __asm__("func_801121A0");
void bt1_audio_heap_init(ALHeap *hp, u8 *base, s32 len) { alHeapInit(hp, base, len); }

/* The Rumble Pak (functions in this libultra, macros in later ones): the
   runtime's, under the game's labels. */
s32 bt1_osMotorStart(OSPfs *pfs) __asm__("func_80113958");
s32 bt1_osMotorStart(OSPfs *pfs) { return __osMotorAccess(pfs, 1); }
s32 bt1_osMotorStop(OSPfs *pfs) __asm__("func_801137F0");
s32 bt1_osMotorStop(OSPfs *pfs) { return __osMotorAccess(pfs, 0); }

/* libultra's quiet NaN (its math data), returned by the gu sinf/cosf. */
union { u32 bits; float f; } const bt1_qnan __asm__("__libm_qnan_f") = { 0x7F810000u };

/* Hang report: the game clock (update_game_clock) and the game mode. */
void n64rt_game_report(void) {
    const volatile u32 *c = (const volatile u32 *)0x801257A0;
    plat_report("  bt1: clock previous %08x%08x start %08x%08x, ticks %d, mode %d",
                (unsigned)c[0], (unsigned)c[1], (unsigned)c[2], (unsigned)c[3],
                *(const volatile s32 *)0x801B4AA8, *(const volatile s32 *)0x8012578C);
    {
        const volatile u8 *r = *(u8 *const volatile *)0x801257D0;
        plat_report("  bt1: render state %p: current %04x active %08x; menu frame index %d", (void *)r,
                    r ? *(const volatile u16 *)(r + 0xD0) : 0, r ? *(const volatile u32 *)(r + 0xD4) : 0,
                    *(const volatile s32 *)0x803276D8);
    }
}

/* set_planar_yaw_transform (func_800A76BC) takes x and z as s32 and stores
   their bits as the matrix's float translation. Some callers declare them
   f32: on MIPS both travel in integer registers, on the PowerPC floats go in
   float registers. Those callers come here (decomp-wii.patch). */
extern void bt1_set_planar_yaw_transform(void *xf, s32 x, s32 z, u16 angle) __asm__("func_800A76BC");
void bt1_set_model_transform_f(void *xf, f32 x, f32 z, u32 angle) {
    union { f32 f; s32 i; } ux, uz;
    ux.f = x;
    uz.f = z;
    bt1_set_planar_yaw_transform(xf, ux.i, uz.i, (u16)angle);
}

/* set_yaw_transform (func_800A7744): the same convention as above, with y. */
extern void bt1_set_yaw_transform(void *xf, s32 x, s32 y, s32 z, u16 angle) __asm__("func_800A7744");
void bt1_set_yaw_transform_f(void *xf, f32 x, f32 y, f32 z, u32 angle) {
    union { f32 f; s32 i; } ux, uy, uz;
    ux.f = x;
    uy.f = y;
    uz.f = z;
    bt1_set_yaw_transform(xf, ux.i, uy.i, uz.i, (u16)angle);
}

/* try_place_unit (func_8009FEE0) takes x and z as floats;
   try_spawn_points_for_entity passes their bits as s32. */
extern s32 bt1_try_place_unit(void *unit, f32 x, f32 z, u16 angle) __asm__("func_8009FEE0");
s32 bt1_try_place_unit_bits(void *unit, s32 x, s32 z, u32 angle) {
    union { f32 f; s32 i; } ux, uz;
    ux.i = x;
    uz.i = z;
    return bt1_try_place_unit(unit, ux.f, uz.f, (u16)angle);
}

/* The test clock is the scheduler's retrace count (game.conf): count script
   frames at controller reads, as the reference player does, not at every
   retrace (plat.h). */
const int n64rt_count_steps_at_poll = 1;

/* scale_display_list_vertex_colors (func_80086DC0) takes the scale as f32;
   copy_model_leaf passes its bits as s32. Unscaled, the tanks' vertex
   colours stayed at half brightness and the wrong models' colours showed. */
extern void bt1_scale_vertex_colors(void *commands, f32 scale) __asm__("func_80086DC0");
void bt1_scale_vertex_colors_bits(void *commands, s32 bits) {
    union { f32 f; s32 i; } u;
    u.i = bits;
    bt1_scale_vertex_colors(commands, u.f);
}

/* More callers whose declarations disagree with the definition about float
   arguments (see set_planar_yaw_transform above; NOTES.md). */
typedef union { f32 f; s32 i; u32 u; } Bt1Bits;

/* apply_unit_damage(unit, s32 amount, u32 attacker, s32 direct):
   update_tank_drive passes a float as the third argument. */
extern s32 bt1_apply_unit_damage(void *unit, s32 amount, u32 attacker, s32 direct) __asm__("func_800983E0");
void bt1_apply_unit_damage_f(void *unit, s32 value, f32 amount, s32 flag) {
    Bt1Bits b;
    b.f = amount;
    bt1_apply_unit_damage(unit, value, b.u, flag);
}

/* ai_set_indexed_float(store, u8 index, f32 value): set_owner_parameter_enabled
   passes the value's bits (0x3F800000). */
extern void bt1_ai_set_indexed_float(void *store, u32 index, f32 value) __asm__("func_800E986C");
void bt1_ai_set_indexed_float_bits(void *store, s32 key, u32 value) {
    Bt1Bits b;
    b.u = value;
    bt1_ai_set_indexed_float(store, (u8)key, b.f);
}

/* func_800A77D4(state, x, y, z, sine, cosine): x, y and z as their bits,
   sine and cosine as floats; draw_pulse_effect passes five floats. */
extern void bt1_matrix_state(void *state, u32 x, u32 y, u32 z, f32 sine, f32 cosine) __asm__("func_800A77D4");
void bt1_matrix_state_f(void *state, f32 x, f32 y, f32 z, f32 sine, f32 cosine) {
    Bt1Bits bx, by, bz;
    bx.f = x;
    by.f = y;
    bz.f = z;
    bt1_matrix_state(state, bx.u, by.u, bz.u, sine, cosine);
}

/* Debug aid (make STACKCHECK=1): GCC's stack protector on the game's code.
   A function whose frame guard was overwritten reports here with the back
   chain's return addresses; the first is just past that function's end
   (wii/bt2/NOTES.md). */
static void bt1_backtrace(const char *why) {
    u32 *sp = (u32 *)__builtin_frame_address(0);
    char line[200];
    int i, n = 0;
    n += snprintf(line + n, sizeof(line) - n, "BT %s:", why);
    for (i = 0; i < 10 && sp != 0 && ((u32)sp & 0xF0000000u) == 0x80000000u; i++) {
        sp = (u32 *)sp[0];
        if (sp == 0 || ((u32)sp & 0xF0000000u) != 0x80000000u) break;
        n += snprintf(line + n, sizeof(line) - n, " %08x", (unsigned)sp[1]);
    }
    plat_log("%s", line);
}
unsigned int __stack_chk_guard = 0x5A3C9E17u;
void __stack_chk_fail(void) {
    static int n;
    if (n++ < 8) bt1_backtrace("stack smashed");
}
