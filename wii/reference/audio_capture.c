/*
 * Mupen64Plus audio plugin that records exactly what the game sends to the
 * N64's audio interface: every buffer handed to the AI, at the rate the game
 * set, as a WAV file. Nothing is played. Used to compare the port's audio
 * against the original's (wii/tools/wavcheck.py reads both).
 *
 * Output file: environment variable N64RT_AUDIO_OUT (default ref-audio.wav).
 * The WAV header is rewritten on every buffer, so the file is valid even if
 * the emulator is killed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define M64P_PLUGIN_PROTOTYPES 1
#include "m64p_common.h"
#include "m64p_plugin.h"
#include "m64p_types.h"

static AUDIO_INFO ai;
static FILE *out;
static unsigned int rate = 22050, dataBytes;
static int ntsc = 1;

static void put32(unsigned char *p, unsigned int v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static void write_header(void) {
    unsigned char h[44];
    memcpy(h, "RIFF", 4); put32(h + 4, 36 + dataBytes); memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16); h[20] = 1; h[21] = 0; h[22] = 2; h[23] = 0; /* PCM, stereo */
    put32(h + 24, rate); put32(h + 28, rate * 4); h[32] = 4; h[33] = 0; h[34] = 16; h[35] = 0;
    memcpy(h + 36, "data", 4); put32(h + 40, dataBytes);
    fseek(out, 0, SEEK_SET);
    fwrite(h, 1, 44, out);
    fseek(out, 0, SEEK_END);
}

EXPORT m64p_error CALL PluginStartup(m64p_dynlib_handle core, void *ctx, void (*dbg)(void *, int, const char *)) {
    const char *path = getenv("N64RT_AUDIO_OUT");
    (void)core; (void)ctx; (void)dbg;
    out = fopen(path ? path : "ref-audio.wav", "wb");
    if (out) write_header();
    return M64ERR_SUCCESS;
}
EXPORT m64p_error CALL PluginShutdown(void) {
    if (out) { write_header(); fclose(out); out = NULL; }
    return M64ERR_SUCCESS;
}
EXPORT m64p_error CALL PluginGetVersion(m64p_plugin_type *type, int *version, int *api, const char **name, int *caps) {
    if (type) *type = M64PLUGIN_AUDIO;
    if (version) *version = 0x010000;
    if (api) *api = 0x020000;
    if (name) *name = "n64rt audio capture";
    if (caps) *caps = 0;
    return M64ERR_SUCCESS;
}

EXPORT int CALL InitiateAudio(AUDIO_INFO info) { ai = info; return 1; }

EXPORT void CALL AiDacrateChanged(int systemType) {
    unsigned int clock = systemType == SYSTEM_PAL ? 49656530 : (systemType == SYSTEM_MPAL ? 48628316 : 48681812);
    ntsc = systemType == SYSTEM_NTSC;
    rate = clock / (*ai.AI_DACRATE_REG + 1);
    if (out) write_header();
}

/* The game queued a buffer: RDRAM holds 16-bit stereo samples, stored as
   host-order 32-bit words (so each word's two halves are swapped). */
EXPORT void CALL AiLenChanged(void) {
    unsigned int addr = *ai.AI_DRAM_ADDR_REG & 0xFFFFFF, len = *ai.AI_LEN_REG & 0x3FFF8, i;
    if (!out || len == 0) return;
    for (i = 0; i < len; i += 4) {
        unsigned int word = *(unsigned int *)(ai.RDRAM + ((addr + i) & 0x7FFFFC));
        short l = (short)(word >> 16), r = (short)(word & 0xFFFF);
        unsigned char b[4] = { (unsigned char)l, (unsigned char)(l >> 8), (unsigned char)r, (unsigned char)(r >> 8) };
        fwrite(b, 1, 4, out);
    }
    dataBytes += len;
    write_header();
}

EXPORT void CALL ProcessAList(void) {}
EXPORT void CALL SetSpeedFactor(int percent) { (void)percent; }
EXPORT void CALL VolumeUp(void) {}
EXPORT void CALL VolumeDown(void) {}
EXPORT int CALL VolumeGetLevel(void) { return 100; }
EXPORT void CALL VolumeSetLevel(int level) { (void)level; }
EXPORT void CALL VolumeMute(void) {}
EXPORT const char *CALL VolumeGetString(void) { return "100%"; }
EXPORT int CALL RomOpen(void) { return 1; }
EXPORT void CALL RomClosed(void) {}
