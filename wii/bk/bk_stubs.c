/* Banjo-Kazooie on the Wii: the entry point and the pieces of the N64
   boot and system code the port replaces. */
#include <ultra64.h>
#include <string.h>
#include "plat.h"

extern void core1_main(void *arg);

/* The boot code (src/boot/bk_boot_1050.c) reads core1 from the cartridge,
   decompresses it into place, records its checksums and calls core1_main.
   The Wii program has core1 built in; the checksums are only read by the
   anti-tamper checks, which this build leaves out (ANTI_TAMPER=0). The
   table of compressed overlays in the cartridge is only for overlay_load,
   which the Wii build does not need. */
static void bk_overlays_init(void);
void bk_entry(void) {
    bk_overlays_init();
    core1_main(NULL);
}

/* Level overlays' variables (ovl_sections.py gathers them per overlay). The
   N64 copies an overlay in from the cartridge each time the game loads it:
   its variables start from their initial values and its bss is cleared.
   Here every overlay is linked in once; the initial data is kept at start
   and put back on each load. Indexed by the game's overlay ids
   (core1/overlaymanager.c). */
#define BK_OVL(name)                                                                           \
    extern char __start_bkov_##name##_data[] __attribute__((weak));                           \
    extern char __stop_bkov_##name##_data[] __attribute__((weak));                            \
    extern char __start_bkov_##name##_bss[] __attribute__((weak));                            \
    extern char __stop_bkov_##name##_bss[] __attribute__((weak));
BK_OVL(emptyLvl) BK_OVL(CC) BK_OVL(MMM) BK_OVL(GV) BK_OVL(TTC) BK_OVL(MM) BK_OVL(BGS) BK_OVL(RBB) BK_OVL(FP)
BK_OVL(CCW) BK_OVL(SM) BK_OVL(cutscenes) BK_OVL(lair) BK_OVL(fight)
#define BK_OVL_ENTRY(name) { __start_bkov_##name##_data, __stop_bkov_##name##_data, \
                             __start_bkov_##name##_bss, __stop_bkov_##name##_bss, NULL }
static struct {
    char *data, *dataEnd, *bss, *bssEnd;
    char *initial;
} sOverlays[] = {
    { NULL, NULL, NULL, NULL, NULL }, /* 0: core2, always there */
    BK_OVL_ENTRY(emptyLvl), BK_OVL_ENTRY(CC), BK_OVL_ENTRY(MMM), BK_OVL_ENTRY(GV), BK_OVL_ENTRY(TTC),
    BK_OVL_ENTRY(MM), BK_OVL_ENTRY(BGS), BK_OVL_ENTRY(RBB), BK_OVL_ENTRY(FP), BK_OVL_ENTRY(CCW),
    BK_OVL_ENTRY(SM), BK_OVL_ENTRY(cutscenes), BK_OVL_ENTRY(lair), BK_OVL_ENTRY(fight),
};
#define BK_NUM_OVL ((int)(sizeof(sOverlays) / sizeof(sOverlays[0])))

/* At start, before the game runs: keep each overlay's initial data, clear
   its bss (the sections are outside the program's own bss). */
static void bk_overlays_init(void) {
    extern void *malloc(unsigned long);
    int i;
    unsigned int total = 0;
    for (i = 1; i < BK_NUM_OVL; i++) {
        unsigned int n = sOverlays[i].data ? (unsigned int)(sOverlays[i].dataEnd - sOverlays[i].data) : 0;
        if (n) {
            sOverlays[i].initial = malloc(n);
            if (sOverlays[i].initial) memcpy(sOverlays[i].initial, sOverlays[i].data, n);
            total += n;
        }
        if (sOverlays[i].bss && sOverlays[i].bssEnd > sOverlays[i].bss)
            memset(sOverlays[i].bss, 0, (unsigned int)(sOverlays[i].bssEnd - sOverlays[i].bss));
    }
    plat_log("bk: %u bytes of overlay data kept", total);
}

/* overlay_load (src/core1/overlay.c, patched): the game loads a level
   overlay. Its code is linked in; its variables start over. */
void bk_overlay_loaded(s32 id) {
    plat_log("bk: overlay %d loaded", (int)id);
    if (id <= 0 || id >= BK_NUM_OVL) return;
    if (sOverlays[id].initial)
        memcpy(sOverlays[id].data, sOverlays[id].initial, (unsigned int)(sOverlays[id].dataEnd - sOverlays[id].data));
    if (sOverlays[id].bss && sOverlays[id].bssEnd > sOverlays[id].bss)
        memset(sOverlays[id].bss, 0, (unsigned int)(sOverlays[id].bssEnd - sOverlays[id].bss));
}

/* Microcode markers: the game passes their addresses in its tasks; the
   runtime picks its display list interpreter by them (F3DEX 1.x). The
   audio microcode's are never run. */
long long int gspF3DEX_fifoTextStart[2], gspF3DEX_fifoDataStart[2];
long long int gspL3DEX_fifoTextStart[2], gspL3DEX_fifoDataStart[2];
long long int n_aspMainTextStart[2], n_aspMainDataStart[2];

/* Audio: the game's n_audio players run on the runtime's synthesizer
   (audio_naudio.c, classic mode), which serves the n_alSyn* voice calls.
   This variant of n_audio keeps its players in the synthesizer's state too
   (n_syn, set by n_alInit to the game's globals): the sound effects code
   (core1/code_5650.c) finds its sound player as n_syn->n_sndp. Those
   fields are kept as the game's own n_alSynNew and add-player functions
   keep them (n_synthesizer.c, n_synaddplayer.c). */
#include "n_synth.h"
extern void n_alSynAddPlayer(ALPlayer *client);
void n_alSynAddSeqPlayer(ALPlayer *client) {
    ALPlayer **slot[] = { &n_syn->n_seqp1, &n_syn->n_seqp2, (ALPlayer **)&n_syn->unk5C, (ALPlayer **)&n_syn->unk60,
                          (ALPlayer **)&n_syn->unk64, (ALPlayer **)&n_syn->unk68, (ALPlayer **)&n_syn->unk6C,
                          (ALPlayer **)&n_syn->unk70 };
    unsigned int i;
    n_alSynAddPlayer(client);
    for (i = 0; i < sizeof(slot) / sizeof(slot[0]); i++) {
        if (*slot[i] == NULL) {
            *slot[i] = client;
            break;
        }
    }
}
void n_alSynAddSndPlayer(ALPlayer *client) {
    n_alSynAddPlayer(client);
    if (n_syn->n_sndp == NULL) n_syn->n_sndp = (void *)client;
}
void n_alSynSetPriority(N_ALVoice *voice, s16 priority) { (void)voice; (void)priority; }
void n_alSynStartVoiceParams(N_ALVoice *v, ALWaveTable *w, f32 pitch, s16 vol, ALPan pan, u8 fxmix, ALMicroTime t) {
    alSynStartVoiceParams(NULL, (ALVoice *)v, w, pitch, vol, pan, fxmix, t);
}
void n_alSynNew(ALSynConfig *config) {
    static ALGlobals globals;
    n_syn->head = NULL;
    n_syn->n_seqp1 = NULL;
    n_syn->n_seqp2 = NULL;
    n_syn->unk5C = n_syn->unk60 = n_syn->unk64 = n_syn->unk68 = n_syn->unk6C = n_syn->unk70 = NULL;
    n_syn->n_sndp = NULL;
    n_syn->curSamples = 0;
    n_syn->outputRate = config->outputRate;
    alInit(&globals, config);
}
void n_alSynDelete(void) {}
Acmd *n_alAudioFrame(Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen) {
    return alAudioFrame(cmdList, cmdLen, outBuf, outLen);
}

/* System pieces with nothing to do here. */
u32 osDpGetStatus(void) { return 0; }
void osDpSetStatus(u32 data) { (void)data; }
void rmonPrintf(const char *fmt, ...) { (void)fmt; }
/* No Controller Pak. The Rumble Pak (osMotorInit, osMotorStart, osMotorStop)
   is the runtime's. */
s32 osPfsInit(OSMesgQueue *mq, OSPfs *pfs, int channel) { (void)mq; (void)pfs; (void)channel; return PFS_ERR_NOPACK; }

/* make STACKCHECK=1: GCC's stack protector (as for Global
   Assault). A function whose frame guard was overwritten reports its
   back chain; the first address is just past the function that overran. */
extern int snprintf(char *, unsigned long, const char *, ...);
unsigned int __stack_chk_guard = 0x5A3C9E17u;
void __stack_chk_fail(void) {
    static int n;
    u32 *sp = (u32 *)__builtin_frame_address(0);
    char line[200];
    int i, k = 0;
    if (n++ >= 8) return;
    k += snprintf(line + k, sizeof(line) - k, "BT stack smashed:");
    for (i = 0; i < 10 && sp != 0 && ((u32)sp & 0xE0000000u) == 0x80000000u; i++) {
        sp = (u32 *)sp[0];
        if (sp == 0 || ((u32)sp & 0xE0000000u) != 0x80000000u) break;
        k += snprintf(line + k, sizeof(line) - k, " %08x", (unsigned)sp[1]);
    }
    plat_log("%s", line);
}
