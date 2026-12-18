/*
 * Mupen64Plus input plugin that plays an n64rt test script (the same
 * "press"/"stick" lines the Wii test build reads from sd:/hm64/test.txt), so
 * the original ROM can be driven to the same scenes as the port and the two
 * compared. At each "shot" line it asks the emulator for a screenshot (they
 * are numbered in order; run-reference.sh renames them), and it stops the
 * emulator after the last line.
 *
 * Script path: environment variable N64RT_TEST_SCRIPT.
 *
 * Frames are game logic steps, not video frames: the game calls rand() once
 * per step, so a step is counted whenever the generator's state (read from
 * emulated RAM) has changed between two controller polls. The Wii test build
 * counts the same way, which keeps both in sync whatever the loading times.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define M64P_PLUGIN_PROTOTYPES 1
#include <dlfcn.h>
#include <stdint.h>

#include "m64p_common.h"
#include "m64p_debugger.h"
#include "m64p_frontend.h"
#include "m64p_plugin.h"
#include "m64p_types.h"

#define MAX_EVENTS 4096
typedef struct {
    unsigned frame, length;
    unsigned buttons; /* BUTTONS.Value bits */
    int x, y, stick;
    int port; /* 0-3 */
} Event;
static int portsUsed = 1;
static int pak; /* script line "pak": controller 1 has a Controller Pak */
/* Script lines "poke <frame> <addr> <value>" (32-bit) and "pokeb" (byte):
   store into the game's RAM at that frame, as the port's test player does. */
#define MAX_POKES 64
static struct { unsigned frame, addr, value; int byte; } pokes[MAX_POKES];
static int pokeCount;
/* "peek <frame> <hex address> <words>": print 32-bit words of RAM to stderr
   (the run log) at that frame, to compare a variable with the port's. */
static struct { unsigned frame, addr, words, chunk; } peeks[MAX_POKES];
static int peekCount;
static Event events[MAX_EVENTS];
static int eventCount;
static unsigned shots[MAX_EVENTS];
static int shotCount, shotNext;
static unsigned lastFrame; /* last frame any script line refers to */
static unsigned frame;
/* "clockstep <hex address>": each game step advances the script by the
   32-bit value there (the game's own time per frame, in retraces) instead of
   by 1, so script frames are game time on both sides whatever the frame
   rate. prevFrame is the frame before the latest step. */
static uint32_t stepAddr;
/* "stallclock <n> [from]": from script frame <from> on (loads before it
   keep their exact timing), once the clock value has not changed for n
   controller polls (the game is paused: Banjo-Kazooie stops gGlobalTimer), the script
   advances one frame per poll (polls come once per retrace), so a script can
   work a pause menu. n must be more than the retraces a step can take. The
   port counts retraces the same way. */
static unsigned stallPolls, stallFrom, stalled;
static unsigned prevFrame;
static int started;

/* N64 address of the game's rand() state (sRandNext in the decomp). */
static uint32_t randAddr = 0x8013cdf0;
static int32_t lastRand;
static ptr_DebugMemGetPointer memPtr;
static ptr_CoreDoCommand coreCmd;

static unsigned parse_buttons(const char *s) {
    static const struct {
        const char *name;
        unsigned bit;
    } names[] = { { "DR", 0x0001 }, { "DL", 0x0002 }, { "DD", 0x0004 }, { "DU", 0x0008 },
                  { "START", 0x0010 }, { "Z", 0x0020 }, { "B", 0x0040 }, { "A", 0x0080 },
                  { "CR", 0x0100 }, { "CL", 0x0200 }, { "CD", 0x0400 }, { "CU", 0x0800 },
                  { "R", 0x1000 }, { "L", 0x2000 } };
    unsigned b = 0;
    char buf[64], *tok;
    strncpy(buf, s, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    for (tok = strtok(buf, "+"); tok; tok = strtok(NULL, "+")) {
        unsigned i;
        for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
            if (strcmp(tok, names[i].name) == 0) b |= names[i].bit;
    }
    return b;
}

static void load_script(void) {
    const char *path = getenv("N64RT_TEST_SCRIPT");
    char line[128], btn[64];
    FILE *f = path ? fopen(path, "r") : NULL;
    if (!f) return;
    while (fgets(line, sizeof(line), f) && eventCount < MAX_EVENTS) {
        Event *e = &events[eventCount];
        memset(e, 0, sizeof(*e));
        if (sscanf(line, "clockstep %x", &stepAddr) == 1) {
            continue;
        }
        if (sscanf(line, "stallclock %u %u", &stallPolls, &stallFrom) >= 1) {
            continue;
        }
        if (sscanf(line, "press %u %u %63s", &e->frame, &e->length, btn) == 3) {
            int port = 1;
            sscanf(line, "press %*u %*u %*s %d", &port);
            e->port = (port >= 1 && port <= 4) ? port - 1 : 0;
            e->buttons = parse_buttons(btn);
        } else if (sscanf(line, "stick %u %u %d %d", &e->frame, &e->length, &e->x, &e->y) == 4) {
            int port = 1;
            sscanf(line, "stick %*u %*u %*d %*d %d", &port);
            e->port = (port >= 1 && port <= 4) ? port - 1 : 0;
            e->stick = 1;
        } else {
            unsigned sf;
            if (strncmp(line, "pak", 3) == 0) pak = 1; /* a Controller Pak in controller 1 */
            if (peekCount < MAX_POKES &&
                sscanf(line, "peek %u %x %u", &peeks[peekCount].frame, &peeks[peekCount].addr, &peeks[peekCount].words) == 3) {
                peeks[peekCount].chunk = 0;
                peekCount++;
            } else if (peekCount < MAX_POKES &&
                       sscanf(line, "peeksum %u %x %u %u", &peeks[peekCount].frame, &peeks[peekCount].addr,
                              &peeks[peekCount].words, &peeks[peekCount].chunk) == 4 && peeks[peekCount].chunk) {
                peekCount++;
            } else if (pokeCount < MAX_POKES &&
                (sscanf(line, "pokeb %u %x %x", &pokes[pokeCount].frame, &pokes[pokeCount].addr, &pokes[pokeCount].value) == 3 ||
                 sscanf(line, "poke %u %x %x", &pokes[pokeCount].frame, &pokes[pokeCount].addr, &pokes[pokeCount].value) == 3)) {
                pokes[pokeCount].byte = strncmp(line, "pokeb", 5) == 0;
                pokeCount++;
            }
            if (sscanf(line, "shot %u", &sf) == 1 && shotCount < MAX_EVENTS) {
                shots[shotCount++] = sf;
                if (sf > lastFrame) lastFrame = sf;
            }
            continue;
        }
        if (e->frame + e->length > lastFrame) lastFrame = e->frame + e->length;
        portsUsed |= 1 << e->port;
        eventCount++;
    }
    fclose(f);
    {   /* shots in frame order */
        int a, b;
        for (a = 0; a < shotCount; a++)
            for (b = a + 1; b < shotCount; b++)
                if (shots[b] < shots[a]) { unsigned t = shots[a]; shots[a] = shots[b]; shots[b] = t; }
    }
    fprintf(stderr, "input_script: %d events from %s\n", eventCount, path);
}

EXPORT m64p_error CALL PluginStartup(m64p_dynlib_handle core, void *ctx, void (*dbg)(void *, int, const char *)) {
    (void)ctx; (void)dbg;
    if (started) return M64ERR_ALREADY_INIT;
    memPtr = (ptr_DebugMemGetPointer)dlsym(core, "DebugMemGetPointer");
    coreCmd = (ptr_CoreDoCommand)dlsym(core, "CoreDoCommand");
    if (getenv("N64RT_RAND_ADDR")) randAddr = (uint32_t)strtoul(getenv("N64RT_RAND_ADDR"), NULL, 16);
    started = 1;
    load_script();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL PluginShutdown(void) {
    started = 0;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL PluginGetVersion(m64p_plugin_type *type, int *version, int *api, const char **name, int *caps) {
    if (type) *type = M64PLUGIN_INPUT;
    if (version) *version = 0x010000;
    if (api) *api = 0x020100;
    if (name) *name = "n64rt scripted input";
    if (caps) *caps = 0;
    return M64ERR_SUCCESS;
}

EXPORT void CALL InitiateControllers(CONTROL_INFO info) {
    int i;
    for (i = 0; i < 4; i++) {
        info.Controls[i].Present = (portsUsed >> i) & 1;
        info.Controls[i].RawData = 0;
        info.Controls[i].Plugin = (i == 0 && pak) ? PLUGIN_MEMPAK : PLUGIN_NONE;
    }
}

EXPORT void CALL GetKeys(int control, BUTTONS *keys) {
    int i;
    keys->Value = 0;
    if (control < 0 || control > 3) return;
    if (control == 0) {   /* report game steps per 600 controller polls (10 s of video frames) */
        static unsigned polls, lastTicks;
        if (++polls % 600 == 0) {
            fprintf(stderr, "RATE polls %u steps %u (+%u)\n", polls, frame, frame - lastTicks);
            lastTicks = frame;
        }
    }

    if (control == 0 && memPtr) {
        /* The emulator keeps RAM as host-order 32-bit words. */
        uint8_t *ram = (uint8_t *)memPtr(M64P_DBG_PTR_RDRAM);
        int32_t now = ram ? *(const int32_t *)(ram + (randAddr & 0x7FFFFC)) : 0;
        int advanced = 0;
        if (now != lastRand) {
            lastRand = now;
            prevFrame = frame;
            if (stepAddr) {
                uint32_t step = *(const uint32_t *)(ram + (stepAddr & 0x7FFFFC));
                frame += step >= 1 && step <= 30 ? step : 1;
            } else {
                frame++;
            }
            stalled = 0;
            advanced = 1;
        } else if (stallPolls && frame >= stallFrom && ++stalled >= stallPolls) {
            /* "stallclock": the clock is stopped (a game paused). */
            prevFrame = frame;
            frame++;
            advanced = 1;
        }
        if (advanced) {
            {
                int k;
                for (k = 0; k < peekCount; k++) {
                    unsigned w;
                    if (stepAddr ? (peeks[k].frame <= prevFrame || peeks[k].frame > frame) : peeks[k].frame != frame) continue;
                    if (peeks[k].chunk) {
                        /* "peeksum": one FNV-1a sum of the 32-bit words per chunk. */
                        unsigned c;
                        for (c = 0; c < peeks[k].words; c += peeks[k].chunk) {
                            uint32_t h = 2166136261u;
                            for (w = c; w < c + peeks[k].chunk && w < peeks[k].words; w++)
                                h = (h ^ *(const uint32_t *)(ram + ((peeks[k].addr + w * 4) & 0x7FFFFC))) * 16777619u;
                            fprintf(stderr, "PEEKSUM %08x %08x\n", peeks[k].addr + c * 4, h);
                        }
                        continue;
                    }
                    fprintf(stderr, "PEEK %u %08x:", frame, peeks[k].addr);
                    for (w = 0; w < peeks[k].words; w++)
                        fprintf(stderr, " %08x", *(const uint32_t *)(ram + ((peeks[k].addr + w * 4) & 0x7FFFFC)));
                    fprintf(stderr, "\n");
                }
                for (k = 0; k < pokeCount; k++) {
                    if (stepAddr ? (pokes[k].frame <= prevFrame || pokes[k].frame > frame) : pokes[k].frame != frame) continue;
                    if (pokes[k].byte) ram[(pokes[k].addr & 0x7FFFFF) ^ 3] = (uint8_t)pokes[k].value;
                    else *(uint32_t *)(ram + (pokes[k].addr & 0x7FFFFC)) = pokes[k].value;
                    fprintf(stderr, "POKE %u %08x = %x\n", frame, pokes[k].addr, pokes[k].value);
                }
            }
            if (getenv("N64RT_WATCH")) { /* debug: log a big-endian u16 in RAM whenever it changes */
                static unsigned last = 0xFFFFFFFF;
                uint32_t wa = (uint32_t)strtoul(getenv("N64RT_WATCH"), NULL, 16) & 0x7FFFFF;
                unsigned v = (ram[wa ^ 3] << 8) | ram[(wa + 1) ^ 3];
                if (v != last) { fprintf(stderr, "WATCH %u %04x\n", frame, v); last = v; }
            }
            if (getenv("N64RT_WATCH32")) { /* debug: the same for a big-endian u32 */
                static unsigned last32 = 0x12345678;
                uint32_t wa = (uint32_t)strtoul(getenv("N64RT_WATCH32"), NULL, 16) & 0x7FFFFC;
                unsigned v = *(uint32_t *)(ram + wa);
                if (v != last32) { fprintf(stderr, "WATCH32 %u %08x\n", frame, v); last32 = v; }
            }
            while (shotNext < shotCount && shots[shotNext] <= frame) {
                if (coreCmd) coreCmd(M64CMD_TAKE_NEXT_SCREENSHOT, 0, NULL);
                shotNext++;
                break; /* one screenshot per video frame */
            }
            if (frame > lastFrame + 5 && coreCmd) coreCmd(M64CMD_STOP, 0, NULL);
        }
    }
    for (i = 0; i < eventCount; i++) {
        const Event *e = &events[i];
        if (e->port != control) continue;
        /* With clockstep a step can jump over a short press: it counts if
           its window overlaps the step. */
        if (stepAddr ? (frame < e->frame || prevFrame >= e->frame + e->length)
                     : (frame < e->frame || frame >= e->frame + e->length)) continue;
        if (e->stick) {
            keys->X_AXIS = e->x;
            keys->Y_AXIS = e->y;
        } else {
            keys->Value |= e->buttons;
        }
    }
}

EXPORT void CALL ControllerCommand(int control, unsigned char *command) { (void)control; (void)command; }
EXPORT void CALL ReadController(int control, unsigned char *command) { (void)control; (void)command; }
EXPORT int CALL RomOpen(void) { frame = 0; prevFrame = 0; lastRand = 0; shotNext = 0; stalled = 0; return 1; }
EXPORT void CALL RomClosed(void) {}
EXPORT void CALL SDL_KeyDown(int keymod, int keysym) { (void)keymod; (void)keysym; }
EXPORT void CALL SDL_KeyUp(int keymod, int keysym) { (void)keymod; (void)keysym; }
