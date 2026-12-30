/* Rugrats: Scavenger Hunt on the n64rt runtime: the N64 image, the
   branches that make N64 function addresses callable, and libultra pieces
   the decomp has as assembly or that the runtime does differently.
   NOTES.md has the plan this implements. */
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
   data), its BSS (0x80057280 to 0x800C7E30) and the RAM above it the
   game uses, to the top of 4 MB. Below 0x80003400 the Wii keeps its
   exception vectors and system globals, so that part of the code (none of
   it called through an address in the data, NOTES.md) is not copied. */
#define IMAGE_LO 0x80003400u
#define IMAGE_ROM (0x1000u + (IMAGE_LO - 0x80000400u))
#define IMAGE_DATA_END 0x80057280u
#define IMAGE_HI 0x80400000u

/* The image below 0x80003400, where the Wii keeps its own things: the code
   there is the boot and the debug port (left out), but the game's rodata
   (constants, strings) sits between it. D_ names there point here
   (gen_syms.py). */
u8 rugrats_lowimage[IMAGE_LO - 0x80000400u] __attribute__((aligned(32)));

/* libultra's boot variables at 0x80000300.. (rugrats.ld). */
s32 osResetType = 0;

/* gen_syms.py: every N64 function's address and its Wii function. */
extern const struct { unsigned int n64; void *wii; } n64rt_trampolines[];

/* What the N64 entry point jumps to, after clearing the BSS. */
extern void rugrats_boot(void) __asm__("func_800279B0");
extern u64 D_80056040; /* osClockRate */

void rugrats_entry(void *arg) {
    unsigned int i, n = 0;
    (void)arg;
    memcpy((void *)IMAGE_LO, plat_rom + IMAGE_ROM, IMAGE_DATA_END - IMAGE_LO);
    memcpy(rugrats_lowimage, plat_rom + 0x1000u, sizeof rugrats_lowimage);
    /* Pointers in the data to strings in that rodata (269 words in the
       tables at 0x80052AC0..0x80054Axx: menu labels, character names,
       board messages, the credits) would read the Wii's own low memory:
       they point into the copy instead. No code word has this form
       (0x8000xxxx is `lb $zero` with base $zero), and the low image holds
       no such pointers itself. */
    {
        u32 *w;
        for (w = (u32 *)IMAGE_LO; w < (u32 *)IMAGE_DATA_END; w++)
            if (*w >= 0x80000400u && *w < IMAGE_LO) *w = (u32)rugrats_lowimage + (*w - 0x80000400u);
    }
    memset((void *)IMAGE_DATA_END, 0, IMAGE_HI - IMAGE_DATA_END);
    for (i = 0; n64rt_trampolines[i].n64 != 0; i++, n++) {
        u32 *at = (u32 *)n64rt_trampolines[i].n64;
        s32 d = (s32)((u32)n64rt_trampolines[i].wii - n64rt_trampolines[i].n64);
        *at = 0x48000000u | ((u32)d & 0x03FFFFFCu);
    }
    sync_code(IMAGE_LO, IMAGE_DATA_END);
    /* libultra's osClockRate (D_80056040, 62.5 MHz in the image):
       osInitialize makes it the CPU counter's rate (3/4 of it), which the
       main loop divides osGetTime by for each step's time. The runtime's
       osInitialize leaves the image alone: at 62.5 MHz the game's clock ran
       at 3/4 speed, and the opening's speech and animations went out of
       step (each line started early, over the last). */
    D_80056040 = D_80056040 * 3 / 4;
    plat_log("rugrats: N64 image loaded, %u function addresses branch to the Wii build", n);
    rugrats_boot();
}


/* The interrupt-mask and status-register helpers, and the development
   debug port: nothing to do on the Wii. */
#define STUB(addr, ret, name, args) ret name args __asm__("func_" #addr); ret name args
STUB(800039F0, u32, rg_disable_interrupt_bit0, (void)) { return 0; }
STUB(80003A28, void, rg_set_status_register_bits, (u32 bits)) { (void)bits; }
STUB(80004CA4, u32, rg_read_status_register, (void)) { return 0; }
STUB(80004CB0, void, rg_write_status_register, (u32 v)) { (void)v; }
STUB(80003A58, s32, rg_debug_pi_write_word, (u32 a, u32 v)) { (void)a; (void)v; return 0; }
STUB(80003A90, s32, rg_debug_pi_read_word, (u32 a, u32 *v)) { (void)a; if (v) *v = 0; return 0; }
STUB(80003ACC, void, rg_debug_delay, (s32 n)) { (void)n; }
STUB(80003EB0, s32, rg_debug_pi_write_bytes, (u32 a, void *p, s32 n)) { (void)a; (void)p; (void)n; return 0; }
STUB(800040DC, s32, rg_debug_transfer_memory, (u32 a, void *p, s32 n)) { (void)a; (void)p; (void)n; return 0; }
STUB(8000428C, s32, rg_debug_port_copy_to_cart, (u32 a, void *p, s32 n)) { (void)a; (void)p; (void)n; return 0; }
STUB(800046C8, s32, rg_debug_port_send_command, (u32 c, u32 a, u32 b)) { (void)c; (void)a; (void)b; return -1; }

/* n_audio's frame call (libmus's audio thread): the runtime's mixer, as
   for the classic library (audio_naudio.c, N64RT_AUDIO_CLASSIC). */
STUB(80040A40, Acmd *, rg_n_alAudioFrame, (Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen)) {
    return alAudioFrame(cmdList, cmdLen, outBuf, outLen);
}
/* n_alInit: the output rate from the configuration; the runtime's mixer
   needs nothing else. */
STUB(8003EF10, void, rg_n_alInit, (void *g, ALSynConfig *c)) { alInit((ALGlobals *)g, c); }
STUB(8003EF54, void, rg_n_alClose, (void *g)) { (void)g; }
STUB(80040440, void, rg_n_alSynDelete, (void)) {}
/* libmus's custom reverb change (change_custom_effect). */
extern void n64rt_audio_fx_load(const s32 *params);
STUB(80042270, void, rg_n_fx_reinit, (void *fx)) { n64rt_audio_fx_load((const s32 *)fx); }
STUB(8004C070, s32, rg_n_alFxParam, (void *filter, s32 param, void *value)) { (void)filter; (void)param; (void)value; return 0; }
/* mus_audio_init's call that sets up the synthesizer (n_alInit's work):
   only the output rate matters to the runtime's mixer. A local stands in
   for the game's globals, whose layout is n_audio's, not the classic one. */
STUB(80041E00, void, rg_n_syn_init, (void *syn, ALSynConfig *c)) {
    static ALGlobals g;
    (void)syn;
    alInit(&g, c);
}

/* The speech mixer (mix_stream_channels): audio microcode commands on the
   N64, native here (shared with the Elmo games). */
#include "speech_mix.h"
extern SpeechStream *D_800C4300;
extern u16 D_800C4304;
extern void func_800441CC(SpeechStream *channel, u32 amount);
STUB(8004381C, Acmd *, rg_mix_stream_channels, (Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen)) {
    (void)cmdLen;
    speech_mix(D_800C4300, D_800C4304, func_800441CC, outBuf, outLen);
    return cmdList;
}

/* gu_sinf / gu_cosf's constants (libultra's math data). */
const f32 floating_zero = 0.0f;
const union { u32 bits; f32 f; } sine_nan = { 0x7F810000u }, cosine_nan = { 0x7F810000u };

/* The boot microcode's end (submit_frame_gfx_task: its size); the runtime
   runs no microcode. */
long long int rspbootTextEnd[1];

/* emit_textured_rectangle (MIPS assembly in the decomp): one character of
   the current font as a TEXRECT into the display list the font's slot
   points to. Returns the advance, or -1 with no font set. */
extern u8 *D_8006D688; /* the font */
extern s32 D_8006D684; /* the frame's display-list set */
extern u8 *D_8006D680; /* the display-list sets */
STUB(8001FA40, s32, rg_emit_textured_rectangle, (u8 ch, u16 x, u16 y)) {
    u8 *font = D_8006D688, *g;
    u32 *slot, *p, adv;
    s16 dl, dy;
    if (font == NULL) return -1;
    g = font + ch * 8;
    adv = g[0x50];
    dl = *(s16 *)(g + 0x56);
    if (dl != -1) {
        u32 u = g[0x51];
        slot = (u32 *)(D_8006D680 + D_8006D684 * 28832 + dl * 4);
        dy = (s16)(*(u16 *)(font + 0x12) - g[0x52]);
        p = (u32 *)*slot;
        *slot += 8;
        p[0] = 0xE4000000u | ((((adv + x) << 2) & 0xFFF) << 12) | (((u + y + dy) << 2) & 0xFFF);
        p[1] = (((x << 2) & 0xFFF) << 12) | (((y + dy) << 2) & 0xFFF);
        p = (u32 *)*slot;
        *slot += 8;
        p[0] = 0xB4000000u;
        p[1] = (u32)*(u16 *)(g + 0x54) << 21;
        p = (u32 *)*slot;
        *slot += 8;
        p[0] = 0xB3000000u;
        p[1] = 0x04000400u;
    }
    return (s32)adv + *(s32 *)(font + 0x14);
}

/* The GSM speech decoder's assembly, in C (shared with the Elmo games). */
#include "gsm_decode.h"
STUB(800456E0, void, rg_gsm_rpe_decode, (s16 xmax, s16 mc, s16 *xmc, s16 *erp)) { gsm_rpe_decode(xmax, mc, xmc, erp); }
STUB(800457D4, void, rg_gsm_long_term, (u8 *state, s16 nc, s16 bc, s16 *erp)) { gsm_long_term(state, nc, bc, erp); }
STUB(80045A54, void, rg_gsm_short_term, (u8 *state, s16 *wt, s16 *out)) { gsm_short_term(state, wt, out); }

/* osDpSetNextBuffer: the scheduler's RDP-only tasks; the runtime draws each
   graphics task whole, so there is nothing to start. */
s32 rugrats_osDpSetNextBuffer(void *buf, u64 size) __asm__("func_80051C80");
s32 rugrats_osDpSetNextBuffer(void *buf, u64 size) { (void)buf; (void)size; return 0; }
