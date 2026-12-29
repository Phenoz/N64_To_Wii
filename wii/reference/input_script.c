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
#define MAX_POKES 256
/* "pokep <frame> <pointer> <offset> <value>": 32 bits at the address the
   pointer holds plus the offset (a variable in an allocated object). */
static struct { unsigned frame, addr, value, off; int byte, ptr; } pokes[MAX_POKES];
static int pokeCount;
/* "peek <frame> <hex address> <words>": print 32-bit words of RAM to stderr
   (the run log) at that frame, to compare a variable with the port's. */
static struct { unsigned frame, addr, words, chunk; } peeks[MAX_POKES];
static int peekCount;
/* "dump <frame>": all of RAM, in the N64's byte order, to ram-<frame>.bin in
   the folder N64RT_DUMP_DIR names (for wii/tools/mipsrun.py). */
static unsigned dumps[16];
static int dumpCount;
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
/* "clockticks": the script advances by as much as the clock value rose, not
   by one per controller poll that finds it changed. For a game whose clock
   variable counts its steps and which, when the emulated CPU is busy, polls
   less than once a step (Elmo's Letter Adventure under water: 566 steps to
   440 polls). The port counts at every retrace and ignores the line. */
static int clockTicks;
/* "stallclock <n> [from [to]]": from script frame <from> on (loads before it
   keep their exact timing) and before <to>, once the clock value has not changed for n
   controller polls (the game is paused: Banjo-Kazooie stops gGlobalTimer), the script
   advances one frame per poll (polls come once per retrace), so a script can
   work a pause menu. n must be more than the retraces a step can take. The
   port counts retraces the same way. */
static unsigned stallPolls, stallFrom, stalled, stallTo = ~0u;
/* "sync <frame> <hex address>": the script's frame becomes <frame> when the
   32-bit word there first turns nonzero (an event, such as a race starting
   after a load the two sides take different times over); if <frame> comes
   first, counting waits just before it. With "ms" after the address the
   variable is the game's time in milliseconds, and from then on the frame
   is <frame> plus that time in 60ths of a second, so both sides are
   compared at the same game time (this emulator's frames are 3.8% longer
   than the N64's: it times them in video clock cycles, 48.68 MHz, against
   the CPU counter's 46.875). "from <frame>" at the end: watch only from
   that script frame on (a word set earlier too). "ge <n>": when it has
   reached n (a counter). The port does the same. */
static unsigned syncFrame, synced, syncMs, syncFrom, syncLeast;
static uint32_t syncAddr;
static int32_t syncBase;
static unsigned prevFrame;
static int started;

/* "break <hex pc> <hex address> <words>": each time the game executes the
   instruction at <pc>, print <words> 32-bit words from <address> ("BREAK"
   lines on stderr); "breakpoke <hex pc> <hex address> <hex value>" stores a
   32-bit value there instead (both run in the order given), so a test can
   set a variable at a point in the code rather than at a frame (Perfect
   Dark's random seed just before the arena's spawn point is chosen, inside
   the load). Uses the core's debugger: run with
   REF_SET="Core[EnableDebugger]=True;Core[R4300Emulator]=1" (the
   recompiler does not stop at breakpoints). */
/* "pokeif <frame> <watch> eq|ne <w> <address> <value>": from script frame
   <frame> on, at every controller poll (not once at a frame) while the 32-bit
   word at <watch> is (eq) or is not (ne) <w>, store <value> at <address>: a
   variable set at a point in the game's code rather than at a frame, which
   the two sides sample at different points of a game step (Perfect Dark's
   seed while the arena's load is pending, after the menu's last random
   draw). The port does the same. */
#define MAX_POKEIFS 8
static struct { unsigned frame, watch, w, addr, value, fired; int ne, active; } pokeifs[MAX_POKEIFS];
static int pokeifCount;

#define MAX_BREAKS 32
static struct { uint32_t pc, addr, value; int poke; } breaks[MAX_BREAKS];
static int breakCount;
static ptr_DebugSetRunState dbgSetRunState;
static ptr_DebugStep dbgStep;
static ptr_DebugBreakpointCommand dbgBreak;
static ptr_DebugSetCallbacks dbgSetCallbacks;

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
        if (pokeifCount < MAX_POKEIFS) {
            char op[4] = "";
            if (sscanf(line, "pokeif %u %x %2s %x %x %x", &pokeifs[pokeifCount].frame, &pokeifs[pokeifCount].watch, op,
                       &pokeifs[pokeifCount].w, &pokeifs[pokeifCount].addr, &pokeifs[pokeifCount].value) == 6 &&
                (strcmp(op, "eq") == 0 || strcmp(op, "ne") == 0)) {
                pokeifs[pokeifCount].ne = op[0] == 'n';
                pokeifCount++;
                continue;
            }
        }
        if (breakCount < MAX_BREAKS &&
            (sscanf(line, "breakpoke %x %x %x", &breaks[breakCount].pc, &breaks[breakCount].addr, &breaks[breakCount].value) == 3 ||
             sscanf(line, "break %x %x %u", &breaks[breakCount].pc, &breaks[breakCount].addr, &breaks[breakCount].value) == 3)) {
            breaks[breakCount].poke = strncmp(line, "breakpoke", 9) == 0;
            breakCount++;
            continue;
        }
        if (strncmp(line, "clockticks", 10) == 0) {
            clockTicks = 1;
            continue;
        }
        if (sscanf(line, "clockstep %x", &stepAddr) == 1) {
            continue;
        }
        if (sscanf(line, "sync %u %x", &syncFrame, &syncAddr) == 2) {
            char unit[4] = "";
            sscanf(line, "sync %*u %*x %3s", unit);
            syncMs = strcmp(unit, "ms") == 0;
            const char *from = strstr(line, " from ");
            syncFrom = from ? (unsigned)strtoul(from + 6, NULL, 10) : 0;
            from = strstr(line, " ge ");
            syncLeast = from ? (unsigned)strtoul(from + 4, NULL, 10) : 1;
            if (!syncFrame || (syncAddr & 3)) syncAddr = 0;
            continue;
        }
        if (sscanf(line, "stallclock %u %u %u", &stallPolls, &stallFrom, &stallTo) >= 1) {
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
            if (dumpCount < 16 && sscanf(line, "dump %u", &dumps[dumpCount]) == 1) dumpCount++;
            if (peekCount < MAX_POKES &&
                sscanf(line, "peek %u %x %u", &peeks[peekCount].frame, &peeks[peekCount].addr, &peeks[peekCount].words) == 3) {
                peeks[peekCount].chunk = 0;
                peekCount++;
            } else if (peekCount < MAX_POKES &&
                       sscanf(line, "peeksum %u %x %u %u", &peeks[peekCount].frame, &peeks[peekCount].addr,
                              &peeks[peekCount].words, &peeks[peekCount].chunk) == 4 && peeks[peekCount].chunk) {
                peekCount++;
            } else if (pokeCount < MAX_POKES &&
                       sscanf(line, "pokep %u %x %x %x", &pokes[pokeCount].frame, &pokes[pokeCount].addr,
                              &pokes[pokeCount].off, &pokes[pokeCount].value) == 4) {
                pokes[pokeCount].byte = 0;
                pokes[pokeCount].ptr = 1;
                pokeCount++;
            } else if (pokeCount < MAX_POKES &&
                (sscanf(line, "pokeb %u %x %x", &pokes[pokeCount].frame, &pokes[pokeCount].addr, &pokes[pokeCount].value) == 3 ||
                 sscanf(line, "poke %u %x %x", &pokes[pokeCount].frame, &pokes[pokeCount].addr, &pokes[pokeCount].value) == 3)) {
                pokes[pokeCount].byte = strncmp(line, "pokeb", 5) == 0;
                pokes[pokeCount].ptr = 0;
                pokeCount++;
            }
            if (sscanf(line, "shot %u", &sf) == 1 && shotCount < MAX_EVENTS) {
                /* N64RT_SHOT_LATE: the console shows a step's picture this
                   many steps after computing it; the port's screenshot is
                   of the step itself. */
                if (getenv("N64RT_SHOT_LATE")) sf += atoi(getenv("N64RT_SHOT_LATE"));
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

static void dbg_init(void) {
    int i;
    for (i = 0; i < breakCount; i++) {
        int j, dup = 0;
        for (j = 0; j < i; j++) dup |= breaks[j].pc == breaks[i].pc;
        if (!dup) dbgBreak(M64P_BKP_CMD_ADD_ADDR, breaks[i].pc, NULL);
    }
    fprintf(stderr, "input_script: debugger on, %d break lines\n", breakCount);
    dbgSetRunState(M64P_DBG_RUNSTATE_RUNNING);
    dbgStep();
}

/* Called when the core stops: at a breakpoint (or once at the start). */
static void dbg_update(unsigned int pc) {
    int i;
    uint8_t *ram = memPtr ? (uint8_t *)memPtr(M64P_DBG_PTR_RDRAM) : NULL;
    for (i = 0; ram && i < breakCount; i++) {
        if (breaks[i].pc != pc) continue;
        if (breaks[i].poke) {
            *(uint32_t *)(ram + (breaks[i].addr & 0x7FFFFC)) = breaks[i].value;
            fprintf(stderr, "BREAKPOKE %u %08x %08x = %x\n", frame, pc, breaks[i].addr, breaks[i].value);
        } else {
            unsigned w;
            fprintf(stderr, "BREAK %u %08x %08x:", frame, pc, breaks[i].addr);
            for (w = 0; w < breaks[i].value && w < 64; w++)
                fprintf(stderr, " %08x", *(const uint32_t *)(ram + ((breaks[i].addr + w * 4) & 0x7FFFFC)));
            fprintf(stderr, "\n");
        }
    }
    dbgSetRunState(M64P_DBG_RUNSTATE_RUNNING);
    dbgStep();
}

static void dbg_vi(void) {}

EXPORT m64p_error CALL PluginStartup(m64p_dynlib_handle core, void *ctx, void (*dbg)(void *, int, const char *)) {
    (void)ctx; (void)dbg;
    if (started) return M64ERR_ALREADY_INIT;
    memPtr = (ptr_DebugMemGetPointer)dlsym(core, "DebugMemGetPointer");
    coreCmd = (ptr_CoreDoCommand)dlsym(core, "CoreDoCommand");
    if (getenv("N64RT_RAND_ADDR")) randAddr = (uint32_t)strtoul(getenv("N64RT_RAND_ADDR"), NULL, 16);
    started = 1;
    load_script();
    if (breakCount) {
        dbgSetRunState = (ptr_DebugSetRunState)dlsym(core, "DebugSetRunState");
        dbgStep = (ptr_DebugStep)dlsym(core, "DebugStep");
        dbgBreak = (ptr_DebugBreakpointCommand)dlsym(core, "DebugBreakpointCommand");
        dbgSetCallbacks = (ptr_DebugSetCallbacks)dlsym(core, "DebugSetCallbacks");
        if (dbgSetRunState && dbgStep && dbgBreak && dbgSetCallbacks)
            dbgSetCallbacks(dbg_init, dbg_update, dbg_vi);
        else
            fprintf(stderr, "input_script: this core has no debugger: break lines ignored\n");
    }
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
        int waiting = syncAddr && !synced && frame + 1 >= syncFrame;
        if (now != lastRand && syncAddr && !synced && frame >= syncFrom && *(const uint32_t *)(ram + (syncAddr & 0x7FFFFC)) >= syncLeast) {
            lastRand = now;
            synced = 1;
            syncBase = *(const int32_t *)(ram + (syncAddr & 0x7FFFFC));
            fprintf(stderr, "SYNC at frame %u, now %u\n", frame, syncFrame);
            prevFrame = syncFrame - 1;
            frame = syncFrame;
            stalled = 0;
            advanced = 1;
        } else if (now != lastRand && waiting) {
            lastRand = now;
        } else if (now != lastRand && synced && syncMs) {
            int32_t ms = *(const int32_t *)(ram + (syncAddr & 0x7FFFFC)) - syncBase;
            unsigned f = syncFrame + (ms > 0 ? (unsigned)ms * 3 / 50 : 0);
            lastRand = now;
            if (f > frame) {
                prevFrame = frame;
                frame = f;
                stalled = 0;
                advanced = 1;
            }
        } else if (now != lastRand) {
            int32_t rose = now - lastRand;
            lastRand = now;
            prevFrame = frame;
            if (clockTicks) {
                frame += rose >= 1 && rose <= 30 ? rose : 1;
            } else if (stepAddr) {
                uint32_t step = *(const uint32_t *)(ram + (stepAddr & 0x7FFFFC));
                frame += step >= 1 && step <= 30 ? step : 1;
            } else {
                frame++;
            }
            stalled = 0;
            advanced = 1;
        } else if (stallPolls && !waiting && frame >= stallFrom && frame < stallTo && ++stalled >= stallPolls) {
            /* "stallclock": the clock is stopped (a game paused). */
            prevFrame = frame;
            frame++;
            advanced = 1;
        }
        {
            int k;
            for (k = 0; k < pokeifCount; k++) {
                uint32_t w = *(const uint32_t *)(ram + (pokeifs[k].watch & 0x7FFFFC));
                int on = frame >= pokeifs[k].frame && ((w == pokeifs[k].w) != pokeifs[k].ne);
                if (on) {
                    *(uint32_t *)(ram + (pokeifs[k].addr & 0x7FFFFC)) = pokeifs[k].value;
                    if (!pokeifs[k].active)
                        fprintf(stderr, "POKEIF %08x = %x from frame %u (%08x is %08x)\n", pokeifs[k].addr,
                                pokeifs[k].value, frame, pokeifs[k].watch, w);
                    pokeifs[k].fired++;
                } else if (pokeifs[k].active) {
                    fprintf(stderr, "POKEIF %08x stopped at frame %u after %u polls\n", pokeifs[k].addr, frame,
                            pokeifs[k].fired);
                }
                pokeifs[k].active = on;
            }
        }
        if (advanced) {
            {
                int k;
                for (k = 0; k < peekCount; k++) {
                    unsigned w;
                    if (stepAddr || syncMs || clockTicks ? (peeks[k].frame <= prevFrame || peeks[k].frame > frame) : peeks[k].frame != frame) continue;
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
                for (k = 0; k < dumpCount; k++) {
                    const char *dir = getenv("N64RT_DUMP_DIR");
                    char path[1024];
                    FILE *f;
                    unsigned w;
                    if (!dir || (stepAddr || syncMs || clockTicks ? (dumps[k] <= prevFrame || dumps[k] > frame) : dumps[k] != frame)) continue;
                    snprintf(path, sizeof path, "%s/ram-%05u.bin", dir, dumps[k]);
                    if (!(f = fopen(path, "wb"))) continue;
                    for (w = 0; w < 0x800000; w += 4) {
                        uint32_t v = __builtin_bswap32(*(const uint32_t *)(ram + w));
                        fwrite(&v, 4, 1, f);
                    }
                    fclose(f);
                }
                for (k = 0; k < pokeCount; k++) {
                    if (stepAddr || syncMs || clockTicks ? (pokes[k].frame <= prevFrame || pokes[k].frame > frame) : pokes[k].frame != frame) continue;
                    if (pokes[k].ptr) {
                        uint32_t obj = *(const uint32_t *)(ram + (pokes[k].addr & 0x7FFFFC));
                        if ((obj & 0xFF800003u) == 0x80000000u) {
                            *(uint32_t *)(ram + ((obj + pokes[k].off) & 0x7FFFFC)) = pokes[k].value;
                            fprintf(stderr, "POKE %u %08x (*%08x + %x) = %x\n", frame, obj + pokes[k].off, pokes[k].addr,
                                    pokes[k].off, pokes[k].value);
                        } else
                            fprintf(stderr, "POKE %u skipped: %08x holds %08x\n", frame, pokes[k].addr, obj);
                        continue;
                    }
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
        if (stepAddr || syncMs || clockTicks ? (frame < e->frame || prevFrame >= e->frame + e->length)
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
