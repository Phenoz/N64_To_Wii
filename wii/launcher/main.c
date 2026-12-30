/* n64toWii launcher: one Homebrew Channel entry for all the game ports.

   Lists the ports installed on the SD card, whether each has its ROM next to
   it, and starts the chosen one. A port started from here comes back here when
   it exits. Each port has one folder, sd:/n64wii/<game>/, holding its program
   (boot.dol, meta.xml), the player's ROM (<game>.z64), saves and settings. It
   is outside sd:/apps, so the Homebrew Channel lists only this launcher.

   Each port stays a program of its own (they place the game's variables at
   their N64 addresses, so they cannot share one program). This program is
   linked at 0x81200000, above where any port loads, so it can copy a port
   into memory and jump to it (n64rt/dolboot.c). */
#include <dirent.h>
#include <errno.h>
#include <fat.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wiiuse/wpad.h>

#include "dolboot.h"
#include "sdmount.h"

/* Folders in sd:/n64wii with a program, the test programs' (<game>-test) too:
   32 was too few with those, and the last games were left out of the list. */
#define MAX_GAMES 128

typedef struct {
    char id[32];   /* folder name: sd:/n64wii/<id>/boot.dol, ROM sd:/n64wii/<id>/<id>.z64 */
    char name[64]; /* from meta.xml */
    char version[24]; /* likewise: the build's date (wii/version.txt) */
    int hasRom;
} Game;

static Game games[MAX_GAMES];
static int gameCount;
/* What the scan saw, shown when it found no game (a photo of the screen then
   says why). */
static char scanNote[256];
static GXRModeObj *rmode;
static void *xfb;
static volatile int quit;

static void on_power(void) { quit = 2; }
static void on_reset(u32 irq, void *ctx) { (void)irq; (void)ctx; quit = 1; }
static void on_wiimote_power(s32 chan) { (void)chan; quit = 2; }

static int read_buttons(void);

static int file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

/* The text between <tag> and </tag> in a small XML file, or "" */
static void xml_value(const char *xml, const char *tag, char *out, size_t size) {
    char open[32], close[32];
    const char *a, *b;
    snprintf(open, sizeof(open), "<%s>", tag);
    snprintf(close, sizeof(close), "</%s>", tag);
    out[0] = 0;
    a = strstr(xml, open);
    if (a == NULL) return;
    a += strlen(open);
    b = strstr(a, close);
    if (b == NULL || (size_t)(b - a) >= size) return;
    memcpy(out, a, b - a);
    out[b - a] = 0;
}

static int by_name(const void *a, const void *b) { return strcmp(((const Game *)a)->name, ((const Game *)b)->name); }

/* Before the shared folder, a port was installed as sd:/apps/<id>/ with its
   ROM and saves in sd:/<id>/. Move those files into sd:/n64wii/<id>/ (never
   over a file already there) and the old program out of the Homebrew
   Channel's list. Returns the number of files moved. */
static int move_old_files(const char *id) {
    char from[160], to[160];
    DIR *d;
    struct dirent *e;
    int moved = 0;
    snprintf(from, sizeof(from), "sd:/%.31s", id);
    d = opendir(from);
    if (d != NULL) {
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.' || strlen(e->d_name) > 100) continue;
            snprintf(from, sizeof(from), "sd:/%.31s/%.100s", id, e->d_name);
            snprintf(to, sizeof(to), "sd:/n64wii/%.31s/%.100s", id, e->d_name);
            if (!file_exists(to) && rename(from, to) == 0) moved++;
        }
        closedir(d);
        snprintf(from, sizeof(from), "sd:/%.31s", id);
        unlink(from); /* only if now empty */
    }
    /* The old Homebrew Channel entry: only if it is one of ours. */
    snprintf(from, sizeof(from), "sd:/apps/%.31s/meta.xml", id);
    {
        FILE *f = fopen(from, "r");
        char xml[2048], coder[64];
        size_t n;
        if (f != NULL) {
            n = fread(xml, 1, sizeof(xml) - 1, f);
            fclose(f);
            xml[n] = 0;
            xml_value(xml, "coder", coder, sizeof(coder));
            if (strcmp(coder, "n64toWii") == 0) {
                static const char *const files[] = { "boot.dol", "meta.xml", "icon.png" };
                int i;
                for (i = 0; i < 3; i++) {
                    snprintf(from, sizeof(from), "sd:/apps/%.31s/%.100s", id, files[i]);
                    unlink(from);
                }
                snprintf(from, sizeof(from), "sd:/apps/%.31s", id);
                unlink(from);
                moved++;
            }
        }
    }
    return moved;
}

static void note(const char *fmt, const char *arg) {
    size_t n = strlen(scanNote);
    if (n < sizeof(scanNote) - 1) snprintf(scanNote + n, sizeof(scanNote) - n, fmt, arg);
}

static void scan_games(void) {
    DIR *d = opendir("sd:/n64wii");
    struct dirent *e;
    gameCount = 0;
    scanNote[0] = 0;
    if (d == NULL) {
        note("sd:/n64wii could not be opened (%s). sd:/ has:", strerror(errno));
        d = opendir("sd:/");
        if (d != NULL) {
            while ((e = readdir(d)) != NULL) note(" %.20s", e->d_name);
            closedir(d);
        }
        return;
    }
    note("%s", "sd:/n64wii has:");
    while ((e = readdir(d)) != NULL && gameCount < MAX_GAMES) {
        char path[160], xml[2048];
        FILE *f;
        size_t n;
        Game *g = &games[gameCount];
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(g->id)) continue;
        note(" %.20s", e->d_name);
        snprintf(path, sizeof(path), "sd:/n64wii/%.31s/boot.dol", e->d_name);
        if (!file_exists(path)) {
            note("%s", "(no boot.dol)");
            continue;
        }
        strcpy(g->id, e->d_name);
        g->name[0] = g->version[0] = 0;
        snprintf(path, sizeof(path), "sd:/n64wii/%.31s/meta.xml", e->d_name);
        f = fopen(path, "r");
        if (f != NULL) {
            n = fread(xml, 1, sizeof(xml) - 1, f);
            fclose(f);
            xml[n] = 0;
            xml_value(xml, "name", g->name, sizeof(g->name));
            xml_value(xml, "version", g->version, sizeof(g->version));
        }
        if (!g->name[0]) strcpy(g->name, g->id);
        gameCount++;
    }
    closedir(d);
    qsort(games, gameCount, sizeof(Game), by_name);
}

/* Whether each game has its ROM; files left in the old places are moved first. */
static int check_roms(void) {
    int i, moved = 0;
    char path[160];
    for (i = 0; i < gameCount; i++) {
        moved += move_old_files(games[i].id);
        /* A test program (wii/tools/hw-test.sh: sd:/n64wii/<game>-test) reads
           the game's own ROM, sd:/n64wii/<game>/<game>.z64. */
        char base[32];
        size_t n = strlen(games[i].id);
        snprintf(base, sizeof(base), "%.31s", games[i].id);
        if (n > 5 && strcmp(base + n - 5, "-test") == 0) base[n - 5] = 0;
        snprintf(path, sizeof(path), "sd:/n64wii/%.31s/%.31s.z64", base, base);
        games[i].hasRom = file_exists(path);
    }
    return moved;
}

/* Test batch (wii/tools/hw-batch.sh): sd:/n64wii/batch/queue.txt lists
   "<game> <test>" lines, with each script in sd:/n64wii/batch/<game>-<test>.txt.
   The launcher runs them one after another with no one at the Wii: it puts
   the script in the game's folder as test.txt and starts the test program,
   sd:/n64wii/<game>-test/boot.dol, which comes back here after its last
   screenshot ("quit"); then it moves the program's log (test-run.log) to
   sd:/n64wii/batch/<game>-<test>.log and goes on. progress.txt has a
   "start" line for each test as it starts, so a test is tried once: one
   that crashed or locked up went back to the Homebrew Channel (after 30
   s), and when the launcher is started again the batch goes on with the
   next. The card's batch folder holds the queue and the logs only: the
   player's own files are not touched, and test programs use their own
   save files. */
#define BATCH "sd:/n64wii/batch"

static int copy_file(const char *from, const char *to) {
    static char buf[16 * 1024];
    FILE *in = fopen(from, "rb"), *out;
    size_t n;
    int ok = 1;
    if (in == NULL) return 0;
    out = fopen(to, "wb");
    if (out == NULL) {
        fclose(in);
        return 0;
    }
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) ok = 0;
    fclose(in);
    if (fclose(out) != 0) ok = 0;
    return ok;
}

static void batch_note(const char *what, const char *game, const char *test, const char *detail) {
    FILE *f = fopen(BATCH "/progress.txt", "a");
    SYS_Report("n64toWii launcher: batch: %s %s %s %s\n", what, game, test, detail);
    if (f == NULL) return;
    fprintf(f, "%s %s %s%s%s\n", what, game, test, detail[0] ? " " : "", detail);
    fclose(f);
}

/* The test that was running when the launcher last left for one: its log
   into the batch folder. */
static void batch_collect(void) {
    char game[40], test[64], from[160], to[160];
    FILE *f = fopen(BATCH "/current.txt", "r");
    int got;
    if (f == NULL) return;
    got = fscanf(f, "%39s %63s", game, test);
    fclose(f);
    remove(BATCH "/current.txt");
    if (got != 2) return;
    snprintf(from, sizeof(from), "sd:/n64wii/%s/test-run.log", game);
    snprintf(to, sizeof(to), BATCH "/%s-%s.log", game, test);
    remove(to);
    if (rename(from, to) != 0 && copy_file(from, to)) remove(from);
    batch_note("end", game, test, file_exists(to) ? "log" : "no log");
    snprintf(from, sizeof(from), "sd:/n64wii/%s/test.txt", game);
    remove(from);
}

/* The first test in the queue not yet started; its number and the count. */
static int batch_next(char *game, char *test, int *number, int *count) {
    static char progress[16 * 1024];
    char line[128], g[40], t[64], started[128];
    FILE *f = fopen(BATCH "/progress.txt", "r");
    size_t n = 0;
    int found = 0;
    if (f != NULL) {
        n = fread(progress, 1, sizeof(progress) - 1, f);
        fclose(f);
    }
    progress[n] = 0;
    f = fopen(BATCH "/queue.txt", "r");
    if (f == NULL) return -1;
    *count = 0;
    while (fgets(line, sizeof(line), f) != NULL) {
        if (sscanf(line, "%39s %63s", g, t) != 2) continue;
        (*count)++;
        snprintf(started, sizeof(started), "start %s %s\n", g, t);
        if (!found && strstr(progress, started) == NULL) {
            strcpy(game, g);
            strcpy(test, t);
            *number = *count;
            found = 1;
        }
    }
    fclose(f);
    return found;
}

/* Runs the queue's tests until one is started (this does not return then)
   or none is left. Returns a message for the menu, or NULL with no batch. */
static const char *batch_run(void) {
    static char message[160];
    char game[40], test[64], path[160], dol[160];
    int number = 0, count = 0, r, i;
    batch_collect();
    while ((r = batch_next(game, test, &number, &count)) == 1) {
        int start = 0, stop = 0;
        printf("\x1b[2J\x1b[2;4Hn64toWii: test batch\x1b[4;4HTest %d of %d: %s, %s", number, count, game, test);
        printf("\x1b[6;4HStarting in 5 seconds. A: start now    HOME / START: stop the batch");
        printf("\x1b[8;4HEach test goes on by itself and comes back here. Leave the Wii");
        printf("\x1b[9;4Huntil this screen says the batch is done.");
        fflush(stdout);
        for (i = 0; i < 5 * 60 && !start && !stop && !quit; i++) {
            int b = read_buttons();
            if (b & 4) start = 1;
            if (b & 8) stop = 1;
            VIDEO_WaitVSync();
        }
        if (stop || quit) {
            snprintf(message, sizeof(message), "Test batch stopped before test %d of %d; it goes on next time.", number, count);
            return message;
        }
        snprintf(dol, sizeof(dol), "sd:/n64wii/%s-test/boot.dol", game);
        snprintf(path, sizeof(path), "sd:/n64wii/%s/%s.z64", game, game);
        batch_note("start", game, test, "");
        if (!file_exists(dol) || !file_exists(path)) {
            batch_note("end", game, test, file_exists(dol) ? "no ROM" : "no test program");
            continue;
        }
        snprintf(path, sizeof(path), BATCH "/%s-%s.txt", game, test);
        {
            char to[160];
            snprintf(to, sizeof(to), "sd:/n64wii/%s/test.txt", game);
            if (!copy_file(path, to)) {
                batch_note("end", game, test, "no script");
                continue;
            }
        }
        {
            FILE *f = fopen(BATCH "/current.txt", "w");
            if (f != NULL) {
                fprintf(f, "%s %s\n", game, test);
                fclose(f);
            }
        }
        {
            const char *why = "";
            SYS_Report("n64toWii launcher: batch test %d of %d, %s\n", number, count, dol);
            dolboot_mark();
            dolboot_run(dol, &why);
            dolboot_take_mark(); /* still here: it could not start */
            remove(BATCH "/current.txt");
            batch_note("end", game, test, why);
        }
    }
    if (r < 0) return NULL;
    SYS_Report("n64toWii launcher: batch done, %d tests\n", count);
    snprintf(message, sizeof(message), "Test batch done: all %d tests have run. Take the card back to the PC.", count);
    return message;
}

static void draw(int sel, const char *message) {
    int i;
    printf("\x1b[2J\x1b[2;4Hn64toWii, build " N64WII_VERSION "\x1b[3;4HNative Wii builds of N64 games, from their decompilations");
    if (gameCount == 0) {
        printf("\x1b[6;4HNo game ports found on the SD card.");
        printf("\x1b[8;4HCopy a port's package to the SD card (its n64wii/<game> folder)");
        printf("\x1b[9;4Hand put your own ROM in it, e.g. sd:/n64wii/hm64/hm64.z64.");
        printf("\x1b[11;4H%.70s", scanNote);
        if (strlen(scanNote) > 70) printf("\x1b[12;4H%.70s", scanNote + 70);
        if (strlen(scanNote) > 140) printf("\x1b[13;4H%.70s", scanNote + 140);
    }
    if (gameCount > 0) {
        /* As many rows of the list as fit between the title and the lines
           under it, scrolled to keep the choice in view: printed past the
           screen's last row, the console scrolls everything and the last
           games could not be seen (2026-12-07, 22 folders on the card). */
        int cols = 0, rows = 0, list, top, end;
        CON_GetMetrics(&cols, &rows);
        list = rows - 14; /* two spare rows: TVs cut the picture's edges */
        if (list < 4) list = 4;
        if (list > gameCount) list = gameCount;
        top = sel - list / 2;
        if (top > gameCount - list) top = gameCount - list;
        if (top < 0) top = 0;
        end = top + list;
        if (top > 0) printf("\x1b[5;6H(%d more above)", top);
        for (i = top; i < end; i++) {
            /* All games of one release have the same date: another date is a
               game copied from an older one, which a new build may improve. */
            int older = games[i].version[0] && strcmp(games[i].version, N64WII_VERSION) < 0;
            int dated = strncmp(games[i].version, "20", 2) == 0; /* (all were 0.1 before 2026-12-29) */
            printf("\x1b[%d;4H%s %-38s %s%s%s", 6 + i - top, i == sel ? ">" : " ", games[i].name,
                   games[i].hasRom ? "" : "no ROM  ", older ? "older build " : "", older && dated ? games[i].version : "");
        }
        if (end < gameCount) printf("\x1b[%d;6H(%d more below)", 6 + list, gameCount - end);
        if (!games[sel].hasRom) {
            printf("\x1b[%d;4HPut your own ROM at sd:/n64wii/%s/%s.z64 (big-endian .z64).", 8 + list, games[sel].id,
                   games[sel].id);
        }
        if (message) printf("\x1b[%d;4H%s", 9 + list, message);
        printf("\x1b[%d;4HUp/Down: choose    A: start    HOME / START: back to the Homebrew Channel", 11 + list);
    } else {
        if (message) printf("\x1b[14;4H%s", message);
        printf("\x1b[15;4HUp/Down: choose    A: start    HOME / START: back to the Homebrew Channel");
    }
    fflush(stdout);
}

/* Up (-1), down (1) or neither (0) from the sticks of every controller: the
   Nunchuk's, the Classic Controller's left one, the GameCube controller's. */
static int stick_dir(void) {
    int i, d = 0;
    for (i = 0; i < 4; i++) {
        u32 type;
        int y = PAD_StickY(i);
        if (y > 40) d = -1;
        if (y < -40) d = 1;
        if (WPAD_Probe(i, &type) == WPAD_ERR_NONE && (type == WPAD_EXP_NUNCHUK || type == WPAD_EXP_CLASSIC)) {
            struct expansion_t exp;
            const joystick_t *js;
            float mag, c;
            WPAD_Expansion(i, &exp);
            js = type == WPAD_EXP_NUNCHUK ? &exp.nunchuk.js : &exp.classic.ljs;
            mag = js->mag;
            if (mag != mag || mag < 0.5f) continue; /* NaN when uncalibrated */
            c = cosf(js->ang * (3.14159265f / 180.0f)); /* angle 0 is up */
            if (c > 0.7f) d = -1;
            if (c < -0.7f) d = 1;
        }
    }
    return d;
}

/* Buttons pressed this frame on any controller: 1 up, 2 down, 4 start game,
   8 exit. A stick held up or down moves once, then repeats while held. */
static int read_buttons(void) {
    static int stickHeld, stickLast;
    int i, b = 0, d;
    WPAD_ScanPads();
    PAD_ScanPads();
    for (i = 0; i < 4; i++) {
        u32 w = WPAD_ButtonsDown(i), type = WPAD_EXP_NONE;
        u16 p = PAD_ButtonsDown(i);
        /* Held sideways only without an expansion: its d-pad is turned a
           quarter. The expansion's type from WPAD_Probe, as the games read it
           (WPAD_Data's was "none" with a Nunchuk in, so its d-pad did not
           move the list, 2026-12-07). */
        int sideways = WPAD_Probe(i, &type) == WPAD_ERR_NONE && type == WPAD_EXP_NONE;
        if (w & (WPAD_BUTTON_UP | WPAD_CLASSIC_BUTTON_UP) || p & PAD_BUTTON_UP) b |= sideways && (w & WPAD_BUTTON_UP) ? 0 : 1;
        if (w & (WPAD_BUTTON_DOWN | WPAD_CLASSIC_BUTTON_DOWN) || p & PAD_BUTTON_DOWN) b |= sideways && (w & WPAD_BUTTON_DOWN) ? 0 : 2;
        if (sideways && (w & WPAD_BUTTON_RIGHT)) b |= 1;
        if (sideways && (w & WPAD_BUTTON_LEFT)) b |= 2;
        if (w & (WPAD_BUTTON_A | WPAD_BUTTON_2 | WPAD_CLASSIC_BUTTON_A) || p & PAD_BUTTON_A) b |= 4;
        if (w & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME) || p & PAD_BUTTON_START) b |= 8;
    }
    d = stick_dir();
    if (d != stickLast) stickHeld = 0;
    stickLast = d;
    if (d != 0 && (stickHeld == 0 || (stickHeld >= 24 && stickHeld % 6 == 0))) b |= d < 0 ? 1 : 2;
    stickHeld = d != 0 ? stickHeld + 1 : 0;
    return b;
}

int main(int argc, char **argv) {
    int sel = 0, frames __attribute__((unused)) = 0;
    const char *message = NULL;
    (void)argc;
    (void)argv;

    VIDEO_Init();
    PAD_Init();
    WPAD_Init();
    SYS_SetPowerCallback(on_power);
    SYS_SetResetCallback(on_reset);
    WPAD_SetPowerButtonCallback(on_wiimote_power);
    rmode = VIDEO_GetPreferredMode(NULL);
    xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();

    /* The SD card as the game ports mount it (sdmount.c): fatInitDefault()
       does not mount some cards the ports read, and reports success as soon
       as any device (a USB drive) mounts. */
    if (!sdmount_sd(NULL, NULL, NULL)) {
        printf("\x1b[2;4HCould not read the SD card.\x1b[4;4HPress HOME or START to go back.");
        fflush(stdout);
        while (!quit && !(read_buttons() & 8)) VIDEO_WaitVSync();
        return 0;
    }
    scan_games();
    {
        int moved = check_roms();
        SYS_Report("n64toWii launcher: %d game(s), %d file(s) moved from the old places\n", gameCount, moved);
        if (moved) message = "Moved your ROMs and saves into sd:/n64wii (one folder per game).";
    }
    {
        const char *b = batch_run();
        if (b != NULL) message = b;
    }
    draw(sel, message);

    while (!quit) {
        int b;
        VIDEO_WaitVSync();
        frames++;
        b = read_buttons();
#ifdef LAUNCHER_TEST
        /* Test builds start the first game with a ROM by themselves. */
        if (frames == 60) b = 4;
#endif
        if (!b) continue;
        if (b & 8) break;
        if (gameCount == 0) continue;
        if (b & 1) sel = (sel + gameCount - 1) % gameCount;
        if (b & 2) sel = (sel + 1) % gameCount;
        message = NULL;
        if (b & 4) {
            char path[160];
            if (!games[sel].hasRom) {
                message = "This game needs its ROM first (see above).";
            } else {
                const char *why = NULL;
                snprintf(path, sizeof(path), "sd:/n64wii/%.31s/boot.dol", games[sel].id);
                printf("\x1b[2J\x1b[2;4HStarting %s...", games[sel].name);
                SYS_Report("n64toWii launcher: starting %s\n", path);
                fflush(stdout);
                dolboot_mark();
                dolboot_run(path, &why);
                dolboot_take_mark(); /* still here: clear it again */
                message = why ? why : "Could not start the game.";
            }
        }
        draw(sel, message);
    }
    if (quit == 2) SYS_ResetSystem(SYS_POWEROFF, 0, 0);
    return 0;
}
