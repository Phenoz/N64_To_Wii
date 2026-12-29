/* Scooby-Doo! Classic Creep Capers on the n64rt runtime: the start-up the
   N64's boot code did, and the pieces the runtime replaces. The routines the
   decomp has as MIPS assembly are in scooby_math.c. NOTES.md has the plan this
   implements. */
#include <ultra64.h>
#include <libaudio.h>
#include <stdarg.h>
#include <string.h>
#include "plat.h"

/* The program as loaded on the N64 (ROM 0x1000 -> 0x80038800): code to
   0x80080040, data (the RSP microcodes among it) to 0x800946F0, then the
   variables without a value, cleared by the entry point, to 0x800C2BE0, where
   the game's heap starts. The Wii build takes the data from the ROM. */
#define ROM_OF(address) ((address) - 0x80037800u)
#define DATA_LO 0x80080040u
#define DATA_HI 0x800946F0u

/* Five tables hold the addresses of functions, which are the Wii's here: the
   Wii build has them from the decomp's C (matching/data), at their N64
   addresses. They go into the ROM's image first, then all of it into place. */
extern const struct { unsigned int addr, size; } scooby_data[]; /* wii/ddgq/gen_data.py */

extern u64 gClockRate;
extern s32 gVideoClockHz;
extern void start_game_thread(void);

void scooby_entry(void *arg) {
    int i;
    (void)arg;
    for (i = 0; scooby_data[i].size != 0; i++)
        memcpy((u8 *)plat_rom + ROM_OF(scooby_data[i].addr), (void *)scooby_data[i].addr, scooby_data[i].size);
    memcpy((void *)DATA_LO, plat_rom + ROM_OF(DATA_LO), DATA_HI - DATA_LO);
    plat_log("scooby: the game's data is in place, %d tables are the Wii build's", i);
    start_game_thread();
}

/* libultra's osInitialize, what the game sees of it: the CPU counter runs at
   3/4 of the bus clock, the video clock is NTSC's. */
void initialize_console(void) {
    osInitialize();
    gClockRate = gClockRate * 3 / 4;
    gVideoClockHz = 48681812;
}

/* The initial thread ends in an endless loop at the lowest priority. */
void scooby_idle(void) {
    for (;;) osStopThread(NULL);
}

/* The RSP is always at rest between tasks (the scheduler asks once, after the
   reset button). */
s32 reset_rsp_pc(void) { return 0; }

/* A test's fixed random numbers: its script changes one instruction of the
   original's set_random_seed, which then stores 0 instead of the time a room
   is entered at. The port does not run that code, so it looks for the same
   poke (tests/README.md). */
int scooby_test_poked(u32 address, u32 instruction) {
#ifdef N64RT_SCREENSHOTS
    return *(volatile u32 *)address == instruction;
#else
    (void)address; (void)instruction;
    return 0;
#endif
}

/* No Transfer Pak: "wrong device", as another pak answers. */
s32 transfer_pak_initialize(OSMesgQueue *mq, OSPfs *pfs, s32 port) {
    (void)mq; (void)pfs; (void)port;
    return PFS_ERR_DEVICE;
}

/* The game's text formatter reads its arguments from the caller's stack, where
   MIPS puts them. All of the game's are 32 bits (numbers and strings). */
typedef char *WriteText(char *, const char *, u32);
extern char *format_string_write(char *destination, const char *text, u32 size);
extern s32 write_formatted_output(WriteText *write, char *destination, const char *format, void *arguments);
s32 format_to_string(char *destination, const char *format, ...) {
    u32 words[8];
    va_list ap;
    s32 count;
    int i;
    va_start(ap, format);
    for (i = 0; i < 8; i++) words[i] = va_arg(ap, u32);
    va_end(ap);
    count = write_formatted_output(format_string_write, destination, format, words);
    if (count >= 0) destination[count] = '\0';
    return count;
}

/* ---- Sound: libmus on n_audio, which is the runtime's ------------------- */

/* What the audio interface really runs at (osAiSetFrequency's sum). */
s32 configure_ai_frequency(u32 frequency) {
    u32 divider = (u32)((f32)gVideoClockHz / (f32)frequency + 0.5f);
    return osAiSetFrequency(gVideoClockHz / divider);
}

/* The synthesizer starts with the reverb the game's worker names (its effect
   6 with gInitialDelayParameters); libmus then picks one of six presets. */
extern s32 gInitialDelayParameters[];
extern s32 *gDelayPresets[];
extern s32 gDelayPresetCount;
extern void n64rt_audio_fx_load(const s32 *parameters);
void initialize_effect_engine(void *mixer, ALSynConfig *config) {
    static ALGlobals globals;
    (void)mixer;
    config->fxType = AL_FX_CUSTOM;
    config->params = gInitialDelayParameters;
    alInit(&globals, config);
}
s32 select_effect_preset(s32 index) {
    if (index >= gDelayPresetCount) return 1;
    n64rt_audio_fx_load(gDelayPresets[index]);
    return 0;
}

/* Where the synthesizer asks for sample data: it reads the ROM itself. */
void *audio_callback_address(void) { return NULL; }

/* The audio worker's own way to wait for a picture and to hand over its work
   (gDefaultAudioHooks): the game puts its own in their place at the start. */
void subscribe_audio_worker(void *hooks) { (void)hooks; plat_fatal("Scooby-Doo: the sound's own hooks are not used"); }
void wait_for_audio_frame(void) { plat_fatal("Scooby-Doo: the sound's own hooks are not used"); }
void run_audio_task(void *job) { (void)job; plat_fatal("Scooby-Doo: the sound's own hooks are not used"); }
