/* Global Assault on the n64rt runtime: the N64 image, the branches that make
   N64 function addresses callable, and what the decomp has only as MIPS
   assembly. The same scheme as BattleTanx (wii/bt1/bt1_stubs.c, NOTES.md). */
#include <ultra64.h>
#include <string.h>
#include <stdio.h>
#include "plat.h"

static void sync_code(u32 lo, u32 hi) {
    u32 a;
    for (a = lo & ~31u; a < hi; a += 32) __asm__ volatile("dcbst 0,%0\n\tsync\n\ticbi 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync\n\tisync" : : : "memory");
}

/* ROM 0x1000 -> 0x80071000 (code and initialised data), then the BSS that
   the entry point clears (0x80127E30-0x803B17B0) and the rest of 4 MB. */
#define IMAGE_LO 0x80071000u
#define IMAGE_ROM 0x1000u
#define IMAGE_DATA_END 0x80127E30u
#define IMAGE_HI 0x80400000u

/* N64 RAM below the code segment: cleared and used as a frame buffer
   (graphics_task_init: _bzero(D_80000400, 0x70800)). On the Wii that is the
   system's own low memory, so the name points here instead. */
u8 bt2_lowmem[0x70C00] __asm__("D_80000400") __attribute__((aligned(64)));
s32 osResetType = 0;

extern const struct { unsigned int n64; void *wii; } n64rt_trampolines[];

/* What the entry point (func_80071000) jumps to after clearing the BSS. */
extern void bt2_boot(void) __asm__("func_8009ED9C");

void bt2_entry(void *arg) {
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
    plat_log("bt2: N64 image loaded, %u function addresses branch to the Wii build", n);
    bt2_boot();
}

/* libultra's quiet NaN (its math data), returned by the gu sinf/cosf. */
union { u32 bits; float f; } const bt2_qnan __asm__("__libm_qnan_f") = { 0x7F810000u };

/* Audio: libmus on n_audio. The runtime's synthesizer (classic mode, as for
   Snowboard Kids 2) serves the n_alSyn* voice calls; n_alAudioFrame, which
   the game's audio thread calls each frame, mixes into the game's buffer as
   the runtime's alAudioFrame does. */
#include <libaudio.h>
void n_alSynNew(ALSynConfig *c) {
    static ALGlobals globals;
    alInit(&globals, c);
}
Acmd *n_alAudioFrame(Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen) {
    return alAudioFrame(cmdList, cmdLen, outBuf, outLen);
}

/* libultra's _bzero and _bcopy (assembly in the decomp; also called by
   address, func_80102F10 / func_80102C00). */
void _bzero(void *dst, int len) { memset(dst, 0, len); }
void _bcopy(const void *src, void *dst, int len) { memmove(dst, src, len); }
void bt2_bzero_addr(void *dst, int len) __asm__("func_80102F10");
void bt2_bzero_addr(void *dst, int len) { memset(dst, 0, len); }
void bt2_bcopy_addr(const void *src, void *dst, int len) __asm__("func_80102C00");
void bt2_bcopy_addr(const void *src, void *dst, int len) { memmove(dst, src, len); }

/* The Rumble Pak: the runtime's osMotorInit, osMotorStart and osMotorStop. */

/* The scheduler sets the RSP's PC before a task; the runtime runs tasks
   itself. */
void __osSpSetPc(u32 pc) { (void)pc; }

/* libmus installs this as the main bus's reverb filter handler (a pointer
   the runtime's synthesizer never calls). */
s32 bt2_reverb_handler(void) __asm__("func_80101320");
s32 bt2_reverb_handler(void) { return 0; }

/* The development cartridge's debug channel (early_memory_dispatch): not on
   a Wii. */
void bt2_debug_80078830(void) __asm__("func_80078830");
void bt2_debug_80078830(void) {}
void bt2_debug_80078D50(void) __asm__("func_80078D50");
void bt2_debug_80078D50(void) {}

/* n_audio synthesizer internals that libmus's custom effects code refers to
   (n_syn_custom_fx): the runtime's synthesizer runs the reverb and the
   envelopes itself, so these do nothing. */
s32 alFxParam(void *fx, s32 paramID, void *param) { (void)fx; (void)paramID; (void)param; return 0; }
s32 alFxParamHdl(void *fx, s32 paramID, void *param) { (void)fx; (void)paramID; (void)param; return 0; }
void alN_PVoiceNew(void *pv, void *dma, void *client) { (void)pv; (void)dma; (void)client; }
void init_lpfilter(void *lp) { (void)lp; }
void *n_alEnvmixerPull(void *filter, s32 sampleOffset) { (void)filter; (void)sampleOffset; return 0; }
void n_alSynDelete(void) {}
/* The RDP is driven by the runtime. */
s32 osDpSetNextBuffer(void *buf, u64 size) { (void)buf; (void)size; return 0; }

/* The test clock is a retrace count (game.conf): script frames counted at
   controller reads, as the reference player counts them (plat.h). */
const int n64rt_count_steps_at_poll = 1;

/* Debug aid: log the calling functions' return addresses (the PowerPC back
   chain: each frame's first word points at the caller's, its second word
   holds the return address saved there). */
void bt2_backtrace(const char *why) {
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

/* Debug aid (make STACKCHECK=1): GCC's stack protector on the game's code;
   a function whose frame guard was overwritten reports here. */
unsigned int __stack_chk_guard = 0x5A3C9E17u;
void __stack_chk_fail(void) {
    static int n;
    if (n++ < 8) bt2_backtrace("stack smashed");
}
