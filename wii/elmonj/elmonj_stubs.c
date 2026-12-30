/* Sesame Street: Elmo's Number Journey on the n64rt runtime: the N64
   image, the branches that make N64 function addresses callable, and the
   pieces the decomp has as assembly or that the runtime does differently.
   Letter Adventure's (wii/elmola/elmola_stubs.c) with Number Journey's
   addresses: the same engine, its library 0x1970 bytes higher. */
#include <ultra64.h>
#include <libaudio.h>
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
   data), its BSS (from 0x8007BF20) and the RAM above it the game
   uses, to the top of 4 MB. Below 0x80003400 the Wii keeps its exception
   vectors and system globals; that part of the image is code only. */
#define IMAGE_LO 0x80003400u
#define IMAGE_ROM (0x1000u + (IMAGE_LO - 0x80000400u))
#define IMAGE_DATA_END 0x8007BF20u
#define IMAGE_HI 0x80400000u

/* gen_syms.py: every N64 function's address and its Wii function. */
extern const struct { unsigned int n64; void *wii; } n64rt_trampolines[];
extern const struct { unsigned int n64; void *wii; } n64_low_funcs[];
/* The data after the RSP microcode (rspboot, F3DEX, aspMain's text). */
#define DATA_LO 0x8006EE58u

/* What the N64 entry point jumps to, after clearing the BSS. */
extern void elmonj_boot(s32 arg) __asm__("func_8000C040");

void elmonj_entry(void *arg) {
    unsigned int i, n = 0, lowptrs = 0;
    u32 *p;
    (void)arg;
    memcpy((void *)IMAGE_LO, plat_rom + IMAGE_ROM, IMAGE_DATA_END - IMAGE_LO);
    memset((void *)IMAGE_DATA_END, 0, IMAGE_HI - IMAGE_DATA_END);
    for (i = 0; n64rt_trampolines[i].n64 != 0; i++, n++) {
        u32 *at = (u32 *)n64rt_trampolines[i].n64;
        s32 d = (s32)((u32)n64rt_trampolines[i].wii - n64rt_trampolines[i].n64);
        *at = 0x48000000u | ((u32)d & 0x03FFFFFCu);
    }
    /* Pointers in the data to functions below 0x80003400 (Letter Adventure has
       three in a table): to the Wii functions. The RSP microcode at the
       start of the data is left alone. */
    for (p = (u32 *)DATA_LO; p < (u32 *)IMAGE_DATA_END; p++) {
        for (i = 0; n64_low_funcs[i].n64 != 0; i++)
            if (*p == n64_low_funcs[i].n64) {
                *p = (u32)n64_low_funcs[i].wii;
                lowptrs++;
            }
    }
    sync_code(IMAGE_LO, IMAGE_DATA_END);
    plat_log("elmonj: N64 image loaded, %u function addresses branch to the Wii build, %u data pointers to low functions moved",
             n, lowptrs);
    elmonj_boot(0);
}

#define STUB(addr, ret, name, args) ret name args __asm__("func_" #addr); ret name args

/* n_audio's frame call (libmus's audio thread): the runtime's mixer, as
   for the classic library (audio_naudio.c, N64RT_AUDIO_CLASSIC). */
STUB(80056280, Acmd *, el_n_alAudioFrame, (Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen)) {
    return alAudioFrame(cmdList, cmdLen, outBuf, outLen);
}
/* n_alInit: only the output rate matters to the runtime's mixer. A local
   stands in for the game's globals, whose layout is n_audio's. */
STUB(800559D0, void, el_n_alInit, (void *g, ALSynConfig *c)) {
    static ALGlobals glob;
    (void)g;
    alInit(&glob, c);
}
/* libmus's own copy of it (__MusIntAudManInit's call). */
STUB(800517C0, void, el_n_alInit_mus, (void *g, ALSynConfig *c)) {
    static ALGlobals glob;
    (void)g;
    alInit(&glob, c);
}
STUB(80055A14, void, el_n_alClose, (void *g)) { (void)g; }
STUB(80055C80, void, el_n_alSynDelete, (void)) {}
/* libmus's custom reverb change (ChangeCustomEffect, and its call that
   rebuilds the effect). */
extern void n64rt_audio_fx_load(const s32 *params);
STUB(80051C30, void, el_n_fx_reinit, (void *fx)) { n64rt_audio_fx_load((const s32 *)fx); }
extern s32 D_800778D0; /* the number of custom effects */
extern s32 *D_800778D4[];
s32 ChangeCustomEffect(s32 idx) {
    if (idx >= D_800778D0) return 1;
    n64rt_audio_fx_load(D_800778D4[idx]);
    return 0;
}

/* The speech mixer: audio microcode commands on the N64 (func_800530AC),
   native here (wii/n64rt/speech_mix.h). */
#include "speech_mix.h"
extern SpeechStream *D_800A07C0;
extern s16 D_800A07C4;
extern void func_8006B1EC(SpeechStream *stream, u32 amount);
STUB(800530AC, Acmd *, el_mix_streams, (Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen)) {
    (void)cmdLen;
    speech_mix(D_800A07C0, D_800A07C4, func_8006B1EC, outBuf, outLen);
    return cmdList;
}

/* The GSM speech decoder's assembly (asm/codec/mort_synth.s), in C
   (wii/n64rt/gsm_decode.h): its three entry points from the C decoder. */
#include "gsm_decode.h"
STUB(8006C700, void, el_gsm_rpe_decode, (s16 xmax, s16 mc, s16 *xmc, s16 *erp)) { gsm_rpe_decode(xmax, mc, xmc, erp); }
STUB(8006C7F4, void, el_gsm_long_term, (u8 *state, s16 nc, s16 bc, s16 *erp)) { gsm_long_term(state, nc, bc, erp); }
STUB(8006CA74, void, el_gsm_short_term, (u8 *state, s16 *wt, s16 *out)) { gsm_short_term(state, wt, out); }

/* libultra's boot variable osRomBase (0x80000308 on the N64). */
void *osRomBase = (void *)0xB0000000u;

/* osDpSetNextBuffer: the scheduler's RDP-only tasks; the runtime draws each
   graphics task whole, so there is nothing to start. */
s32 osDpSetNextBuffer(void *buf, u64 size) { (void)buf; (void)size; return 0; }

/* The debugger (rmon) and its print: not on the Wii. */
void osInitRdb(u8 *buf, u32 size) { (void)buf; (void)size; }
void rmonMain(void *arg) {
    static OSMesgQueue q;
    static OSMesg m;
    (void)arg;
    osCreateMesgQueue(&q, &m, 1);
    for (;;) osRecvMesg(&q, NULL, OS_MESG_BLOCK);
}
void osSyncPrintf(const char *fmt, ...) { (void)fmt; }
