/*
 * Wii (libogc) side of n64rt: video/console, input, threads, ROM image.
 */
#include <dirent.h>
#include <errno.h>
#include <fat.h>
#include <ogc/usbstorage.h>
#include <sdcard/wiisd_io.h>
#include <gccore.h>
#include <malloc.h>
#include <ogc/lwp.h>
#include <ogc/lwp_watchdog.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <unistd.h>
#include <wiiuse/wpad.h>
#ifdef N64RT_SCREENSHOTS
#include <network.h> /* test runs over the network */
#endif

#include "plat.h"
#include "dolboot.h"

/* Short name of the game: its folder and file names (sd:/n64wii/hm64/hm64.z64,
   hm64.sra, settings.txt). Set per game by the build. */
#ifndef N64RT_GAME
#define N64RT_GAME "hm64"
#endif

/* N64 RDRAM (KSEG0 0x80000000..0x80400000) maps 1:1 onto the start of the
   Wii's MEM1. The program is linked above it (see the Makefile), so the game's
   hard-coded buffer addresses are simply valid memory. Leave the low system
   area alone; clear the rest so buffers start zeroed as on a cold N64. */
#define N64_RAM_CLEAR_START 0x80025C00
/* N64RT_RAM_SIZE: 8 MB for games that need the Expansion Pak (Perfect Dark). */
#ifndef N64RT_RAM_SIZE
#define N64RT_RAM_SIZE 0x400000
#endif
#define N64_RAM_END (0x80000000u + N64RT_RAM_SIZE)

/* The cartridge image is read from the SD card at startup, so the executable
   itself contains no game data. Only nuPiReadRom copies out of it, so it can
   live anywhere in memory. */
/* Every port lives in sd:/n64wii/<game>/ (program, ROM, saves, settings),
   outside sd:/apps so the Homebrew Channel lists only the launcher. The older
   places (sd:/<game>/) still work. */
#define N64RT_HOME "sd:/n64wii/" N64RT_GAME
static const char *const romPaths[] = {
    N64RT_HOME "/" N64RT_GAME ".z64",
    "sd:/" N64RT_GAME "/" N64RT_GAME ".z64",
    "sd:/" N64RT_GAME ".z64",
    "usb:/n64wii/" N64RT_GAME "/" N64RT_GAME ".z64",
    "usb:/" N64RT_GAME "/" N64RT_GAME ".z64",
    "usb:/" N64RT_GAME ".z64",
};
static char savePath[64];
static char reportPath[64];
static char dataDir[48] = N64RT_HOME; /* the folder the ROM was found in */
static char settingsPath[64];
const unsigned char *plat_rom;
unsigned int plat_rom_size;

GXRModeObj *wii_rmode;
int wii_pillarbox;
void *wii_xfb[3]; /* the third may be NULL (no memory): gfx_gx.c then waits for retraces */
/* The settings menu has a display buffer of its own: in games whose frames are
   copied out by a game thread (Snowboard Kids), a frame finishing as the menu
   opened was copied over the menu's text, and the menu seemed slow to open. */
static void *menuXfb;
volatile int plat_menu_showing; /* game frames do not change the display */
static int consoleOn;
extern char __Arena1Lo[];

/* Dolphin intercepts a function with this exact name when it loads an ELF with
   symbols and copies the text to its log, which lets a headless run be checked.
   On real hardware it is just a console print. */
/* Log lines reach the screen only while starting up (and in error screens);
   once the game runs, the console is the settings menu's and log lines would
   scribble over it. */
static int screenLog = 1;

/* Started by the n64toWii launcher (dolboot.c): exiting goes back to it. */
static int fromLauncher;

__attribute__((noinline)) void OSReport(const char *fmt, ...) {
    if (consoleOn && screenLog) {
        /* Avoid printf/puts here: Dolphin intercepts those too and every line
           would be logged twice. */
        static char buf[2048];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        fwrite(buf, 1, strlen(buf), stdout);
    }
}

/* A game's own debug messages (printf-style, for decomps that keep them):
   logged by test builds only, so the release build keeps its speed. */
void n64rt_game_vlog(const char *fmt, va_list ap) {
#ifdef N64RT_SCREENSHOTS
    char buf[200];
    size_t n;
    vsnprintf(buf, sizeof(buf), fmt, ap);
    n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == ' '))
        buf[--n] = 0;
    if (n)
        plat_log("game: %s", buf);
#else
    (void)fmt;
    (void)ap;
#endif
}

/* Test builds on a real Wii: with a line "sdlog" in test.txt, every log
   line (screenshots included: the "IMG" lines) also goes to test-run.log in
   the game's folder on the SD card, for wii/tools/run-tests.sh to compare
   (N64RT_HW_LOG). Game threads and the platform's screenshot dump both
   write, so under a lock; flushed after each screenshot and on a fatal
   error, so a crash keeps what came before. A flush also syncs the card
   (fsync): until then the file's directory entry keeps its old size, and
   leaving for the launcher without closing the file left it empty (all six
   Wii runs of 2026-12-07). Closed on the way out. */
#ifdef N64RT_SCREENSHOTS
static FILE *sdLog;
static mutex_t sdLogLock = LWP_MUTEX_NULL;
/* Test runs over the network (wii/tools/wii-net-test.py, hw-test.sh net):
   started by wiiload with the argument "n64rt-net=<PC address>:<port>" (or,
   for trying it in Dolphin, with that line in net.txt in the game's
   folder), the test program fetches its script from the PC and sends its
   log there instead of to the card. Buffered: one IOS call per line made
   each screenshot take seconds. */
static char netSpec[64];
static s32 netSock = -1;
static char netBuf[16 * 1024];
static int netLen;
/* For the lock-up report: when the send under way began (0: none), and
   how much has gone. */
static volatile unsigned long long netSendSince;
static volatile int fatalShown; /* the fatal error screen is up: no lock-up report */
static int testOnWii;           /* (with the script's settings, below) */
/* The hang alarm asks the lock-up watch to take a test of the launcher's
   batch back to it (1; 2 once taken). */
static volatile int toLauncher;
static unsigned int netSentKB, netSentRest;
static int in_lockup_report(void);
static void lockup_capture(const char *line);
static void lockup_watch_start(void);
/* A new connection to the PC (netSpec, "a.b.c.d:port") that starts with
   the line hello. The socket, or -1. */
static s32 net_dial(const char *hello) {
    struct sockaddr_in sa;
    char ip[32];
    char *colon = strrchr(netSpec, ':');
    s32 sock;
    if (colon == NULL || colon - netSpec >= (int)sizeof(ip)) return -1;
    memcpy(ip, netSpec, colon - netSpec);
    ip[colon - netSpec] = 0;
    sock = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sock < 0) return -1;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(atoi(colon + 1));
    sa.sin_addr.s_addr = inet_addr(ip);
    if (net_connect(sock, (struct sockaddr *)&sa, sizeof(sa)) < 0 ||
        net_send(sock, hello, strlen(hello), 0) != (s32)strlen(hello)) {
        net_close(sock);
        return -1;
    }
    return sock;
}
/* The log's connection wedges on the Wii (Perfect Dark,
   2026-12-11). Seen from the PC: after a resend, IOS keeps resending the
   same old segment at growing intervals and ignores the PC's
   acknowledgements of everything after it; a new connection works. A
   blocking send then never returned, and closing the socket from another
   thread freed it only sometimes. A non-blocking socket was worse: IOS
   answered "would block" to a send it had taken part of, so the same
   bytes went again (2920 or 2636 of them, many times a screenshot, on the
   Wii, 2026-12-11). So each send waits for room first (net_poll, at most
   2 s) and is at most 1 KB; with no room for 2 s the program closes the
   socket and connects again ("N64RT-NET RESUME"). The
   PC answers with how many bytes of the log it has, and the program sends
   on from there out of netRing, the last 256 KB it sent: nothing is lost
   or repeated. The lock-up thread still closes a send stuck for 4 s, in
   case IOS blocks anyway. */
#define NET_RING (256 * 1024)
static char netRing[NET_RING];
static unsigned int netTotal; /* bytes of the log handed to IOS so far */
static volatile unsigned int netResumes, netResumesLogged, netLost;
static volatile int netWedgeNow; /* debug ("debugwedge"): the next send hangs until cut off */
static volatile int netClosedByWatch; /* the lock-up thread closed the stuck socket itself */
static void net_drop_locked(void) {
    if (netSock >= 0 && !netClosedByWatch) net_close(netSock);
    netClosedByWatch = 0;
    netSock = -1;
}
#define NET_STUCK (2ULL * 60750000ULL) /* 2 s, in time base ticks */
#define NET_POLLIN 0x0001 /* IOS's poll flags (libogc's poll.h) */
#define NET_POLLOUT 0x0008
/* Whether sock is ready (events) within 2 s. The time is kept here: in
   Dolphin a poll with no data came back long before its timeout. */
static int net_ready(s32 sock, u32 events) {
    unsigned long long start = gettime();
    do {
        struct pollsd p;
        s32 r;
        p.socket = sock;
        p.events = events;
        p.revents = 0;
        r = net_poll(&p, 1, 10);
        if (r > 0) return 1;
        if (r < 0 || netClosedByWatch) return 0;
        usleep(2000);
    } while (gettime() - start < NET_STUCK);
    return 0;
}
/* A send of at most 1 KB once there is room: the bytes IOS took, or < 0
   when there was no room for 2 s (or the socket failed). */
static s32 net_send_watched(const void *data, int n) {
    s32 r;
    if (n > 1024) n = 1024;
    netSendSince = gettime();
    if (netWedgeNow) {
        usleep(2100 * 1000); /* debugwedge: as a stuck connection */
        netWedgeNow = 0;
        r = -1;
    } else if (!net_ready(netSock, NET_POLLOUT)) {
        r = -1;
    } else {
        r = net_send(netSock, data, n, 0);
    }
    netSendSince = 0;
    return r;
}
static int net_resume_locked(void) {
    int tries;
    for (tries = 0; tries < 5; tries++) {
        char hello[64], reply[24];
        int len = 0;
        unsigned int got;
        s32 r = 0;
        net_drop_locked();
        if (tries) usleep(300 * 1000);
        snprintf(hello, sizeof(hello), "N64RT-NET RESUME %s\n", N64RT_GAME);
        netSock = net_dial(hello);
        if (netSock < 0) continue;
        /* The PC's answer: how many bytes of the log it has. */
        while (len < (int)sizeof(reply) - 1) {
            r = net_ready(netSock, NET_POLLIN) ? net_recv(netSock, reply + len, 1, 0) : -1;
            if (r != 1 || reply[len] == '\n') break;
            len++;
        }
        if (r != 1) continue;
        reply[len] = 0;
        got = strtoul(reply, NULL, 10);
        if (got > netTotal || netTotal - got > NET_RING) {
            netLost += got > netTotal ? 0 : netTotal - got; /* too far back: lost */
            got = netTotal;
        }
        while (got < netTotal) {
            unsigned int pos = got % NET_RING, n = netTotal - got;
            if (n > NET_RING - pos) n = NET_RING - pos;
            if (n > 4096) n = 4096;
            r = net_send_watched(netRing + pos, n);
            if (r <= 0) break;
            got += r;
        }
        if (got < netTotal) continue;
        netResumes++;
        return 1;
    }
    net_drop_locked();
    return 0;
}
static void net_flush_locked(void) {
    int off = 0;
    while (netSock >= 0 && off < netLen) {
        s32 r;
        int n = netLen - off;
        if (n > 4096) n = 4096;
        r = net_send_watched(netBuf + off, n);
        if (r > 0) {
            int i;
            for (i = 0; i < r; i++) netRing[(netTotal + i) % NET_RING] = netBuf[off + i];
            netTotal += r;
            netSentRest += r;
            netSentKB += netSentRest / 1024;
            netSentRest %= 1024;
            off += r;
            continue;
        }
        if (!net_resume_locked()) break;
    }
    netLen = 0;
}
static void net_put_locked(const char *line) {
    int n = strlen(line);
    if (netSock < 0) return;
    if (netLen + n + 1 > (int)sizeof(netBuf)) net_flush_locked();
    if (n + 1 > (int)sizeof(netBuf)) return;
    memcpy(netBuf + netLen, line, n);
    netLen += n;
    netBuf[netLen++] = '\n';
}
void plat_test_sdlog(const char *line, int flush) {
    if (sdLog == NULL && netSock < 0) return;
    if (in_lockup_report()) {
        lockup_capture(line);
        return;
    }
    LWP_MutexLock(sdLogLock);
    if (sdLog != NULL) {
        fputs(line, sdLog);
        fputc('\n', sdLog);
        if (flush) {
            fflush(sdLog);
            fsync(fileno(sdLog));
        }
    }
    net_put_locked(line);
    if (flush) net_flush_locked();
    LWP_MutexUnlock(sdLogLock);
}
static void sdlog_close(void) {
    if (sdLogLock == LWP_MUTEX_NULL) return;
    LWP_MutexLock(sdLogLock);
    if (sdLog != NULL) fclose(sdLog);
    sdLog = NULL;
    net_put_locked("N64RT-NET END");
    net_flush_locked();
    if (netSock >= 0) {
        net_close(netSock);
        /* Shut the network down before going back to the Homebrew Channel,
           which brings it up again for the next wiiload: left up, the
           Wii dropped off the network after a test (2026-12-08). */
        net_deinit();
    }
    netSock = -1;
    LWP_MutexUnlock(sdLogLock);
}
/* A test the launcher's batch started (hw-batch.sh) that cannot go on (the
   fatal error screen, a lock-up): back to the launcher, which keeps its log
   and starts the next test. Before, such a test waited for a button (a
   graphics lock-up, 2026-12-11) or went to the
   Homebrew Channel, and the rest of the batch was not run. Returns only if
   that failed. Away from the main thread (a lock-up), the log is closed only
   if the main thread does not hold it. */
static void test_back_to_launcher(int onMain, const char *why) {
    static volatile int going;
    if (!testOnWii || !fromLauncher || going) return;
    going = 1;
    if (sdLogLock != LWP_MUTEX_NULL && (onMain || LWP_MutexTryLock(sdLogLock) == 0)) {
        if (!onMain) LWP_MutexUnlock(sdLogLock);
        plat_test_sdlog(why, 1);
        sdlog_close();
    }
    SYS_Report("%s\n", why);
    GX_AbortFrame();
    dolboot_run(DOLBOOT_LAUNCHER_PATH, NULL);
}
/* Connects to netSpec ("a.b.c.d:port") and reads the test script the PC
   sends, up to a line "END". Returns it as a stream, or NULL. */
static FILE *net_open_script(void) {
    static char script[32 * 1024];
    struct sockaddr_in sa;
    char ip[32], hello[96];
    int port, len = 0, tries;
    s32 r = -1;
    char *colon = strrchr(netSpec, ':');
    if (colon == NULL || colon - netSpec >= (int)sizeof(ip)) return NULL;
    memcpy(ip, netSpec, colon - netSpec);
    ip[colon - netSpec] = 0;
    port = atoi(colon + 1);
    /* The Wii's Wi-Fi can take a while to come up after the Homebrew
       Channel hands over: keep trying for about 30 seconds. */
    for (tries = 0; tries < 60; tries++) {
        r = net_init();
        if (r >= 0) break;
        if (r != -EAGAIN) net_deinit();
        usleep(500 * 1000);
    }
    if (r < 0) {
        plat_log("n64rt net: no network (%d)", (int)r);
        return NULL;
    }
    netSock = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (netSock < 0) return NULL;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = inet_addr(ip);
    if (net_connect(netSock, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        plat_log("n64rt net: cannot reach %s", netSpec);
        net_close(netSock);
        netSock = -1;
        return NULL;
    }
    if (sdLogLock == LWP_MUTEX_NULL) LWP_MutexInit(&sdLogLock, false);
    snprintf(hello, sizeof(hello), "N64RT-NET 1 %s\n", N64RT_GAME);
    net_send(netSock, hello, strlen(hello), 0);
    for (;;) {
        char *end;
        if (len == (int)sizeof(script) - 1) break;
        r = net_recv(netSock, script + len, sizeof(script) - 1 - len, 0);
        if (r <= 0) break;
        len += r;
        script[len] = 0;
        end = strstr(script, "\nEND\n");
        if (end != NULL || strncmp(script, "END\n", 4) == 0) {
            len = end != NULL ? end - script + 1 : 0;
            script[len] = 0;
            plat_log("n64rt net: script from %s, %d bytes; log goes there", netSpec, len);
            return fmemopen(script, len ? len : 1, "r");
        }
    }
    plat_log("n64rt net: the script from %s did not end", netSpec);
    net_close(netSock);
    netSock = -1;
    return NULL;
}
static void sdlog_open(const char *dir) {
    char path[128];
    snprintf(path, sizeof(path), "%s/test-run.log", dir);
    if (sdLogLock == LWP_MUTEX_NULL) LWP_MutexInit(&sdLogLock, false);
    sdLog = fopen(path, "w");
    if (sdLog != NULL) setvbuf(sdLog, NULL, _IOFBF, 64 * 1024);
}
#else
void plat_test_sdlog(const char *line, int flush) { (void)line; (void)flush; }
#endif

void plat_log(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
#ifdef N64RT_SCREENSHOTS
    plat_test_sdlog(buf, 0);
    /* Started from the launcher, the program has no symbols for Dolphin to
       hook OSReport by: log through the debug UART instead. */
    if (fromLauncher) {
        SYS_Report("%s\n", buf);
        return;
    }
#endif

    OSReport("%s\n", buf);
}

/* See plat.h. Games whose step value is a retrace count set this to 1. */
__attribute__((weak)) const int n64rt_count_steps_at_poll = 0;
/* Read through a volatile pointer: GCC folds the weak default otherwise, and
   a game's own definition would be ignored. */
#define COUNT_AT_POLL (*(const volatile int *)&n64rt_count_steps_at_poll)
#ifndef N64RT_SCREENSHOTS
void plat_test_poll(void) {}
#endif

void plat_fatal(const char *fmt, ...) {
    static char buf[2048];
    int frames = 0;
    va_list ap;
    if (!consoleOn && wii_xfb[0] != NULL) {
        /* The screen belongs to GX by now: put the text console back. */
        VIDEO_ClearFrameBuffer(wii_rmode, wii_xfb[0], COLOR_BLACK);
        console_init(wii_xfb[0], 16, 16, wii_rmode->fbWidth - 32, wii_rmode->xfbHeight - 32,
                     wii_rmode->fbWidth * VI_DISPLAY_PIX_SZ);
        VIDEO_SetNextFramebuffer(wii_xfb[0]);
        VIDEO_Flush();
    }
    consoleOn = 1;
    screenLog = 1;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OSReport("FATAL: %s\n\nPress any button to return to the loader.\n", buf);
    {
        int i; /* no motor left running */
        for (i = 0; i < 4; i++) {
            PAD_ControlMotor(i, PAD_MOTOR_STOP_HARD);
            WPAD_Rumble(i, 0);
        }
    }
    {
        char line[300];
        snprintf(line, sizeof(line), "FATAL: %.280s", buf);
        plat_test_sdlog(line, 1);
#ifdef N64RT_SCREENSHOTS
        fatalShown = 1;
#endif
    }
    for (;;) {
        VIDEO_WaitVSync();
        /* After a second (so the button that launched us doesn't count). */
        if (++frames > 60) {
            PAD_ScanPads();
            WPAD_ScanPads();
            if (PAD_ButtonsDown(0) || WPAD_ButtonsDown(0)) exit(0);
        }
#ifdef N64RT_SCREENSHOTS
        /* A test over the network: back to the Homebrew Channel after ten
           seconds, for the next test. */
        if (netSpec[0] && frames > 600) {
            sdlog_close();
            exit(0);
        }
        /* One in the launcher's batch: back to it, for the next test. */
        if (frames == 600) test_back_to_launcher(1, "n64rt test: the fatal error screen; back to the launcher");
#endif
    }
}

/* N64 button bits */
#define N64_A 0x8000
#define N64_B 0x4000
#define N64_Z 0x2000
#define N64_START 0x1000
#define N64_DU 0x0800
#define N64_DD 0x0400
#define N64_DL 0x0200
#define N64_DR 0x0100
#define N64_L 0x0020
#define N64_R 0x0010
#define N64_CU 0x0008
#define N64_CD 0x0004
#define N64_CL 0x0002
#define N64_CR 0x0001

/* padState is the main thread's working copy: scan_pads() rebuilds it field by
   field (GameCube pad first, then the Wii Remote on the same port) and the test
   build then applies its script. The game's threads read padShared, which
   publish_pads() replaces in one step, so they never see a half-built state
   (a held button or stick briefly reading as released). */
static unsigned int stallRetraces, totalRetraces; /* stall watchdog; retraces since start */
static PlatPad padState[4];
static PlatPad padShared[4];
static int padSource[4] = { 0, 1, 2, 3 }; /* the Wii controller playing each N64 one */
static void apply_motors(int allOff);

/* Each Wii controller plays as the N64 port with its number, except that an
   empty port 1 takes the first other connected controller: games count
   controllers from port 1 (Snowboard Kids saw none with only a Wii Remote 2
   or a GameCube pad in port 2, and its attract demo said so). */
static int game_options(void); /* below: the options this game declares */

static void publish_pads(void) {
    unsigned int lock = plat_lock();
    int i;
    memcpy(padShared, padState, sizeof(padShared));
    for (i = 0; i < 4; i++) padSource[i] = i;
    if (game_options() & N64RT_OPT_DPAD_ONLY) {
        /* The game reads only the d-pad: let every stick press it too. */
        for (i = 0; i < 4; i++) {
            if (padShared[i].stick_y > 40) padShared[i].buttons |= N64_DU;
            if (padShared[i].stick_y < -40) padShared[i].buttons |= N64_DD;
            if (padShared[i].stick_x > 40) padShared[i].buttons |= N64_DR;
            if (padShared[i].stick_x < -40) padShared[i].buttons |= N64_DL;
        }
    }
    if (!padShared[0].connected) {
        for (i = 1; i < 4; i++) {
            if (padShared[i].connected) {
                padShared[0] = padShared[i];
                memset(&padShared[i], 0, sizeof(padShared[i]));
                padSource[0] = i;
                padSource[i] = 0;
                break;
            }
        }
    }
    plat_unlock(lock);
}

/* Leaving the program: requested from interrupt callbacks (console power and
   reset buttons, a Wii Remote's power button) or the HOME button, carried out
   by the main loop. Without the power callback the console, and Dolphin's
   Stop, wait for a shutdown that never comes. */
enum { QUIT_NONE, QUIT_TO_LOADER, QUIT_POWER_OFF };
static volatile int quitRequest;
/* Settings menu (see run_menu): requested by a button, opened by the main loop. */
static volatile int menuRequest;
static volatile int audioPaused;
#ifdef N64RT_SCREENSHOTS
static int testMenuScript; /* test builds: play a fixed sequence in the menu */
#endif
static void on_power(void) { quitRequest = QUIT_POWER_OFF; }
static void on_reset(u32 irq, void *ctx) { (void)irq; (void)ctx; quitRequest = QUIT_TO_LOADER; }
static void on_wiimote_power(s32 chan) { (void)chan; quitRequest = QUIT_POWER_OFF; }

static int clamp80(int v) {
    /* GameCube sticks reach about +-100; N64 sticks about +-80. */
    v = v * 80 / 100;
    if (v > 80) v = 80;
    if (v < -80) v = -80;
    return v;
}

/* Script line "refclock" (test builds; always 0 in a release build). */
static int refClock;

#ifdef N64RT_SCREENSHOTS
/* ------------------------------------------------------------------ */
/* Scripted test runs (test builds only)                                */
/* ------------------------------------------------------------------ */

/* <game folder>/test.txt drives a headless run. Frames are game logic steps (see
   n64rt_rand_state in plat.h), so the same script reaches the same scene in
   the original ROM (wii/reference). One command per line:
       shot  <frame>                        dump that frame to the debug log
       press <frame> <frames> <buttons> [port]   hold buttons, e.g. A or START+A
       stick <frame> <frames> <x> <y> [port]     hold the stick, -80..80
     (port: controller 1-4, default 1)
       menu  <frame>                        open the settings menu and run a
                                            fixed sequence in it
       set <setting>                        a settings.txt line, e.g. set draw=far
       quit <frame>                         leave as the settings menu's "Exit to
                                            the loader" does
       poke <frame> <address> <value>       store a 32-bit value (hex address
                                            and value) in the game's memory at
                                            that frame, e.g. money for a shop
                                            (run-tests.sh also takes a variable
                                            name: <symbol>[+<offset>])
       pokeb <frame> <address> <value>      the same for one byte (unlock flags)
       pokeif <frame> <watch> eq|ne <w> <address> <value>
                                            from that frame on, store the
                                            value at every controller read
                                            while the word at <watch> is (eq)
                                            or is not (ne) <w>, not once at a
                                            frame: a variable set at a point
                                            in the game's code (Perfect
                                            Dark's seed once the arena's load
                                            is pending, after the menu's last
                                            random draw)
       peek <frame> <address> <words>       log that many 32-bit words from the
                                            game's memory ("PEEK"), as the
                                            reference's plugin does
       peeksum <frame> <address> <words> <chunk>   log a sum of each chunk of
                                            that many words ("PEEKSUM"), to
                                            find where large areas differ
       pak [keep]                           a Controller Pak in controller 1,
                                            freshly formatted (or the one the
                                            last run left, with "keep"). "pak
                                            from <test>": run-tests.sh puts
                                            the pak that test ended with in
                                            place and passes "pak keep"
       fullres                              screenshots at the frame's full
                                            size (640x480) instead of every
                                            other pixel and line (320x240): a
                                            one-pixel line can fall between
                                            those; four times the log
       gfxpause <triangles> <us>            the thread drawing a task sleeps
                                            <us> microseconds every that many
                                            triangles, as it does on a real
                                            Wii when the GPU falls behind
                                            (its command buffer full): other
                                            game threads run in the middle of
                                            a task, which Dolphin never does
       fastforward <frame> [draw]           until that frame: nothing drawn
                                            (unless "draw"),
                                            no sound out, and the time the
                                            game spends waiting (for the
                                            next retrace, a timer) skipped:
                                            the game's clock and retraces
                                            jump ahead whenever every game
                                            thread waits. The game itself
                                            runs as it would: its own work
                                            takes as long as ever, and each
                                            retrace still comes one 60th
                                            of a second later on its clock
       refclock                             the game's clock (osGetTime,
                                            osGetCount) runs 3.85% fast, at
                                            the reference emulator's rate (it
                                            counts video clock cycles, 48.68
                                            MHz, where the console's counter
                                            runs at 46.875): a game that
                                            moves things by its clock (Turok
                                            2) then moves them as far per
                                            frame on both sides
       debughang <frame>                    the main loop stops for good at
                                            that frame, holding the log's
                                            lock (to try the lock-up report)
       debugwedge <frame>                   the next send to the PC hangs
                                            until cut off (to try the resume)
       debugfatal <frame>                   the fatal error screen at that
                                            frame (a batch test goes back to
                                            the launcher after 10 s)
   Without the file, a default set of frames is dumped. */
#define TEST_MAX 2048
typedef struct {
    unsigned int frame, length;
    unsigned short buttons;
    signed char x, y;
    char kind; /* 's'hot, 'p'ress, s't'ick, 'k' poke, 'P' poke through a pointer, 'e' peek */
    unsigned int addr, value;
    unsigned char port; /* 0-3 */
} TestEvent;
static unsigned char testPortsUsed = 1; /* bit per controller port */
static int testPak;                      /* script line "pak" */
int plat_test_fullres;                   /* script line "fullres" (gfx_gx.c) */
unsigned int plat_test_pause_tris, plat_test_pause_us; /* script line "gfxpause" (gfx_gx.c) */
static unsigned int testFfEnd, testFfDraw; /* script line "fastforward" */
static unsigned int testDebugHang;        /* script line "debughang" */
static unsigned int testDebugFatal;       /* script line "debugfatal" */
static unsigned int testDebugWedge;       /* script line "debugwedge" */
/* A test on a real Wii ("sdlog", or a script over the network). */
static int testOnWii;
/* Script lines "watch <address> <size> <name>": game state variables whose
   changes are logged ("STATE <name> <value>") for wii/tools/state_coverage.py. */
#define WATCH_MAX 16
static struct { unsigned int addr, size; int last, seen; char name[32]; } watches[WATCH_MAX];
static int watchCount;
static void apply_setting(const char *line);
static int file_path(char *out, const char *ext);
static TestEvent testEvents[TEST_MAX];
static int testCount;
static unsigned int testFrame;
/* "clockstep <hex address>": each game step advances the script by the
   32-bit value there (the game's time per frame, in retraces) instead of by
   1; as in wii/reference/input_script.c. testPrevFrame: before the step. */
static unsigned int testStepAddr, testPrevFrame;
/* "stallclock <n> [from [to]]": from script frame <from> on (before <to>), once the clock has
   not changed for n retraces (a paused game), one script frame per retrace;
   as in wii/reference/input_script.c. */
static unsigned int testStallRetraces, testStallFrom, testStallTo = ~0u;
/* "sync <frame> <hex address>": the script's frame becomes <frame> when the
   32-bit word there first turns nonzero (an event, such as a race starting
   after a load the two sides take different times over); if <frame> comes
   first, counting waits just before it. With "ms" after the address the
   variable is the game's time in milliseconds, and from then on the frame
   is <frame> plus that time in 60ths of a second, so both sides are
   compared at the same game time (the reference emulator's frames are 3.8%
   longer than the N64's). "from <frame>" at the end: watch only from that
   script frame on (the word was already set earlier: Turok 2's cinema
   flag, set by the boot's cinematics too). "ge <n>": when the word has
   reached n, for a counter (Scooby-Doo's steps in a room: the N64 begins a
   room by catching up on the retraces of its load). As in
   wii/reference/input_script.c. */
static unsigned int testSyncFrame, testSyncAddr, testSynced, testSyncMs, testSyncFrom, testSyncLeast;
static int testSyncBase;
/* "pokeif": see the list of commands above; as in wii/reference/input_script.c. */
#define POKEIF_MAX 8
static struct { unsigned int frame, watch, w, addr, value, fired; int ne, active; } pokeifs[POKEIF_MAX];
static int pokeifCount;

static unsigned short parse_buttons(const char *s) {
    static const struct {
        const char *name;
        unsigned short bit;
    } names[] = { { "A", N64_A },   { "B", N64_B },   { "Z", N64_Z },   { "START", N64_START },
                  { "DU", N64_DU }, { "DD", N64_DD }, { "DL", N64_DL }, { "DR", N64_DR },
                  { "L", N64_L },   { "R", N64_R },   { "CU", N64_CU }, { "CD", N64_CD },
                  { "CL", N64_CL }, { "CR", N64_CR } };
    unsigned short b = 0;
    char tok[16];
    while (*s) {
        unsigned int n = 0, i;
        while (*s && *s != '+' && *s != '\n' && *s != '\r' && n < sizeof(tok) - 1) tok[n++] = *s++;
        tok[n] = 0;
        if (*s == '+') s++; else if (*s) s = "";
        for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
            if (strcmp(tok, names[i].name) == 0) b |= names[i].bit;
    }
    return b;
}

static void test_settings(void);
static void test_load(void) {
    static const unsigned int defaults[] = { 100, 300, 600, 1000, 1500 };
    char line[128];
    unsigned int i;
    FILE *f;
    if (!netSpec[0]) {
        /* Trying the network path in Dolphin: net.txt names the PC. */
        snprintf(line, sizeof(line), "%s/net.txt", dataDir);
        f = fopen(line, "r");
        if (f != NULL) {
            if (fgets(line, sizeof(line), f) != NULL) {
                line[strcspn(line, "\r\n")] = 0;
                snprintf(netSpec, sizeof(netSpec), "%.63s", line);
            }
            fclose(f);
        }
    }
    f = NULL;
    if (netSpec[0]) {
        f = net_open_script();
        if (f == NULL) plat_fatal("test over the network: no script from %s", netSpec);
        lockup_watch_start();
    } else {
        snprintf(line, sizeof(line), "%s/test.txt", dataDir);
        f = fopen(line, "r");
    }
    if (f != NULL && savePath[0]) {
        /* On a real Wii ("sdlog", or a script over the network), the card
           holds the player's own saves: the test uses its own files,
           <game>-test.sra (and .mpk), instead. */
        int onWii = netSpec[0] != 0;
        while (fgets(line, sizeof(line), f) != NULL)
            if (strncmp(line, "sdlog", 5) == 0) onWii = 1;
        rewind(f);
        testOnWii = onWii;
        if (onWii) {
            size_t n = strlen(savePath);
            if (n > 4 && n + 5 < sizeof(savePath)) strcpy(savePath + n - 4, "-test.sra");
            test_settings();
        }
        /* Each scripted run starts with no save data, as the reference run
           does. (A save cannot carry over to a later run anyway: headless
           Dolphin is stopped without writing its SD card back.) */
        remove(savePath);
        plat_log("n64rt test: starting without save data");
    }
    if (f == NULL) {
        for (i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++) {
            testEvents[testCount].kind = 's';
            testEvents[testCount++].frame = defaults[i];
        }
        return;
    }
    while (fgets(line, sizeof(line), f) && testCount < TEST_MAX) {
        TestEvent *e = &testEvents[testCount];
        char btn[64];
        int x, y;
        memset(e, 0, sizeof(*e));
        if (strncmp(line, "set ", 4) == 0) {
            line[strcspn(line, "\r\n")] = 0;
            apply_setting(line + 4);
            plat_log("n64rt test: setting %s", line + 4);
            continue;
        }
        if (strncmp(line, "pak", 3) == 0) {
            char path[64];
            testPak = 1;
            if (strstr(line, "keep") == NULL && file_path(path, ".mpk")) remove(path);
            continue;
        }
        if (sscanf(line, "gfxpause %u %u", &plat_test_pause_tris, &plat_test_pause_us) == 2) continue;
        if (strncmp(line, "noflatcut", 9) == 0) {
            extern int n64rt_no_flat_cut;
            n64rt_no_flat_cut = 1;
            plat_log("n64rt test: flat triangles past the near plane left uncut");
            continue;
        }
        if (strncmp(line, "fullres", 7) == 0) {
            plat_test_fullres = 1;
            continue;
        }
        if (sscanf(line, "fastforward %u", &testFfEnd) == 1) {
            testFfDraw = strstr(line, "draw") != NULL;
            continue;
        }
        if (strncmp(line, "sdlog", 5) == 0) {
            sdlog_open(dataDir);
            plat_log("n64rt test: logging to the SD card (test-run.log)");
            lockup_watch_start();
            continue;
        }
        if (sscanf(line, "stallclock %u %u %u", &testStallRetraces, &testStallFrom, &testStallTo) >= 1) continue;
        /* Debug: at this frame the main loop stops for good, holding the
           log's lock as a hanging send would, to try the lock-up report. */
        if (sscanf(line, "debughang %u", &testDebugHang) == 1) continue;
        if (sscanf(line, "debugfatal %u", &testDebugFatal) == 1) continue;
        /* Debug: at this frame the next send to the PC hangs until the
           lock-up thread cuts it off, to try the resume. */
        if (sscanf(line, "debugwedge %u", &testDebugWedge) == 1) continue;
        if (pokeifCount < POKEIF_MAX) {
            char op[4] = "";
            unsigned int fr, wa, wv, ad, va;
            if (sscanf(line, "pokeif %u %x %2s %x %x %x", &fr, &wa, op, &wv, &ad, &va) == 6 &&
                (!strcmp(op, "eq") || !strcmp(op, "ne")) &&
                wa >= 0x80000000u && wa < 0x81800000u && !(wa & 3) &&
                ad >= 0x80000000u && ad < 0x81800000u && !(ad & 3)) {
                pokeifs[pokeifCount].frame = fr;
                pokeifs[pokeifCount].watch = wa;
                pokeifs[pokeifCount].w = wv;
                pokeifs[pokeifCount].addr = ad;
                pokeifs[pokeifCount].value = va;
                pokeifs[pokeifCount].ne = op[0] == 'n';
                pokeifCount++;
                continue;
            }
        }
        if (strncmp(line, "refclock", 8) == 0) {
            refClock = 1;
            continue;
        }
        if (sscanf(line, "sync %u %x", &testSyncFrame, &testSyncAddr) == 2) {
            char unit[4] = "";
            sscanf(line, "sync %*u %*x %3s", unit);
            testSyncMs = strcmp(unit, "ms") == 0;
            const char *from = strstr(line, " from ");
            testSyncFrom = from ? (unsigned int)strtoul(from + 6, NULL, 10) : 0;
            from = strstr(line, " ge ");
            testSyncLeast = from ? (unsigned int)strtoul(from + 4, NULL, 10) : 1;
            if (testSyncAddr < 0x80000000u || testSyncAddr >= 0x81800000u || (testSyncAddr & 3) || !testSyncFrame)
                testSyncAddr = 0;
            continue;
        }
        if (sscanf(line, "clockstep %x", &testStepAddr) == 1) {
            if (testStepAddr < 0x80000000u || testStepAddr >= 0x81800000u || (testStepAddr & 3)) testStepAddr = 0;
            continue;
        }
        if (sscanf(line, "peeksum %u %x %u %hu", &e->frame, &e->addr, &e->value, &e->buttons) == 4) {
            if (e->addr < 0x80000000u || e->addr >= 0x81800000u || (e->addr & 3) || e->buttons == 0) continue;
            e->kind = 'h';
            testCount++;
            continue;
        }
        if (sscanf(line, "peek %u %x %u", &e->frame, &e->addr, &e->value) == 3) {
            if (e->addr < 0x80000000u || e->addr >= 0x81800000u || (e->addr & 3) || e->value > 64) continue;
            e->kind = 'e';
            testCount++;
            continue;
        }
        /* "pokep <frame> <pointer> <offset> <value>": 32 bits at the address
           the pointer holds plus the offset, for a variable in an object the
           game allocates (the heap is not at the same place on both sides). */
        {
            unsigned int off;
            if (sscanf(line, "pokep %u %x %x %x", &e->frame, &e->addr, &off, &e->value) == 4) {
                if (e->addr < 0x80000000u || e->addr >= 0x81800000u || (e->addr & 3) || (off & 3) || off > 0xFFFF) continue;
                e->buttons = (unsigned short)off;
                e->kind = 'P';
                testCount++;
                continue;
            }
        }
        if (sscanf(line, "pokeb %u %x %x", &e->frame, &e->addr, &e->value) == 3) {
            if (e->addr < 0x80000000u || e->addr >= 0x81800000u) continue; /* MEM1 only */
            e->kind = 'b';
            testCount++;
            continue;
        }
        if (sscanf(line, "poke %u %x %x", &e->frame, &e->addr, &e->value) == 3) {
            /* MEM1 only: the game's variables are at their N64 addresses,
               except static ones (run-tests.sh resolves those by name). */
            if (e->addr < 0x80000000u || e->addr >= 0x81800000u || (e->addr & 3)) continue;
            e->kind = 'k';
            testCount++;
            continue;
        }
        /* The game's RAM written to <save>.ram<frame> on the test SD card,
           to find a variable by what changes between two dumps. */
        if (sscanf(line, "dumpram %u", &e->frame) == 1) {
            e->kind = 'r';
            testCount++;
            continue;
        }
        if (sscanf(line, "quit %u", &e->frame) == 1) {
            e->kind = 'q';
            testCount++;
            continue;
        }
        if (strncmp(line, "watch ", 6) == 0 && watchCount < WATCH_MAX) {
            unsigned int a, sz;
            char nm[32];
            if (sscanf(line, "watch %x %u %31s", &a, &sz, nm) == 3 && a >= 0x80000000u && a < N64_RAM_END &&
                (sz == 1 || sz == 2 || sz == 4)) {
                watches[watchCount].addr = a;
                watches[watchCount].size = sz;
                strcpy(watches[watchCount].name, nm);
                watchCount++;
            }
            continue;
        }
        if (sscanf(line, "menu %u", &e->frame) == 1) {
            e->kind = 'm';
        } else if (sscanf(line, "shot %u", &e->frame) == 1) {
            e->kind = 's';
        } else if (sscanf(line, "press %u %u %63s", &e->frame, &e->length, btn) == 3) {
            int port = 1;
            sscanf(line, "press %*u %*u %*s %d", &port);
            e->port = (unsigned char)((port >= 1 && port <= 4) ? port - 1 : 0);
            e->kind = 'p';
            e->buttons = parse_buttons(btn);
        } else if (sscanf(line, "stick %u %u %d %d", &e->frame, &e->length, &x, &y) == 4) {
            int port = 1;
            sscanf(line, "stick %*u %*u %*d %*d %d", &port);
            e->port = (unsigned char)((port >= 1 && port <= 4) ? port - 1 : 0);
            e->kind = 't';
            e->x = (signed char)x;
            e->y = (signed char)y;
        } else {
            continue;
        }
        testPortsUsed |= 1 << e->port;
        testCount++;
    }
    fclose(f);
    plat_log("n64rt test: %d scripted events", testCount);
}

/* Returns the script frame to label a screenshot with, or 0 for none. A shot
   is taken with the first frame presented at or after its step, as the
   reference does: some modes (Snowboard Kids' split screen) present a frame
   only every other step, so the exact step may never be on screen. */
/* The test script's current frame (for debug traces). */
unsigned int plat_test_frame(void) {
    return testFrame;
}

unsigned int plat_test_shot_due(void) {
    static unsigned int lastShot;
    unsigned int due = 0;
    int i;
    for (i = 0; i < testCount; i++) {
        unsigned int f = testEvents[i].frame;
        if (testEvents[i].kind == 's' && f > lastShot && f <= testFrame && (due == 0 || f < due)) due = f;
    }
    if (due) lastShot = due;
    return due;
}

/* Called at every retrace, after the runtime has read the game's step value:
   counting only on the retraces where input is applied missed a step when two
   fell between them. */
static void test_count_step(void);
void plat_test_poll(void) {
    int i;
    if (COUNT_AT_POLL) test_count_step();
    for (i = 0; i < pokeifCount; i++) {
        unsigned int w = *(volatile unsigned int *)pokeifs[i].watch;
        int on = testFrame >= pokeifs[i].frame && ((w == pokeifs[i].w) != pokeifs[i].ne);
        if (on) {
            *(volatile unsigned int *)pokeifs[i].addr = pokeifs[i].value;
            if (!pokeifs[i].active)
                plat_log("n64rt test: pokeif %08x = %08x from frame %u (%08x is %08x)", pokeifs[i].addr,
                         pokeifs[i].value, testFrame, pokeifs[i].watch, w);
            pokeifs[i].fired++;
        } else if (pokeifs[i].active) {
            plat_log("n64rt test: pokeif %08x stopped at frame %u after %u reads", pokeifs[i].addr, testFrame,
                     pokeifs[i].fired);
        }
        pokeifs[i].active = on;
    }
}

/* Called at every retrace: "stallclock" advances a stopped clock. */
static void test_count_stall(void) {
    static int lastRand;
    static unsigned int stalled;
    if (n64rt_rand_state != lastRand) {
        lastRand = n64rt_rand_state;
        stalled = 0;
    } else if (testStallRetraces && testFrame >= testStallFrom && testFrame < testStallTo && ++stalled >= testStallRetraces &&
               !(testSyncAddr && !testSynced && testFrame + 1 >= testSyncFrame)) {
        testPrevFrame = testFrame;
        testFrame++;
    }
}

static void test_count_step(void) {
    static int lastRand;
    if (n64rt_rand_state != lastRand) {
        lastRand = n64rt_rand_state;
        if (testSyncAddr && !testSynced) {
            if (testFrame >= testSyncFrom && *(volatile unsigned int *)testSyncAddr >= testSyncLeast) {
                testSynced = 1;
                testSyncBase = *(volatile int *)testSyncAddr;
                plat_log("n64rt test: sync at frame %u, now %u", testFrame, testSyncFrame);
                testPrevFrame = testSyncFrame - 1;
                testFrame = testSyncFrame;
                return;
            }
            if (testFrame + 1 >= testSyncFrame) return;
        }
        if (testSyncAddr && testSynced && testSyncMs) {
            int ms = *(volatile int *)testSyncAddr - testSyncBase;
            unsigned int f = testSyncFrame + (ms > 0 ? (unsigned int)ms * 3 / 50 : 0);
            if (f > testFrame) {
                testPrevFrame = testFrame;
                testFrame = f;
            }
            return;
        }
        testPrevFrame = testFrame;
        if (testStepAddr) {
            unsigned int step = *(volatile unsigned int *)testStepAddr;
            testFrame += step >= 1 && step <= 30 ? step : 1;
        } else {
            testFrame++;
        }
#ifdef N64RT_DEBUG_FRAMES
        /* Debug: retraces per script frame, for frames N64RT_DEBUG_FRAMES..+60. */
        if (testFrame >= N64RT_DEBUG_FRAMES && testFrame < N64RT_DEBUG_FRAMES + 60)
            plat_log("FRAME %u at retrace %u", testFrame, totalRetraces);
#endif
#ifdef N64RT_WATCH_SYM
        {
            extern unsigned char N64RT_WATCH_SYM[];
            static unsigned last = 0xFFFFFFFF;
            unsigned v = N64RT_WATCH_SYM[0];
            if (v != last) { plat_log("WATCH %u %02x", testFrame, v); last = v; }
        }
#endif
#ifdef N64RT_WATCH_SEQ
        {
            extern unsigned char gAudioSequences[];
            static unsigned last = 0xFFFFFFFF;
            unsigned v = (gAudioSequences[42] << 8) | gAudioSequences[43];
            if (v != last) { plat_log("WATCH %u %04x", testFrame, v); last = v; }
        }
#endif
    }
}

static void test_watch(void) {
    int i;
    for (i = 0; i < watchCount; i++) {
        unsigned int a = watches[i].addr;
        int v = watches[i].size == 1 ? *(volatile signed char *)a
              : watches[i].size == 2 ? *(volatile short *)a : *(volatile int *)a;
        if (!watches[i].seen || v != watches[i].last) {
            watches[i].seen = 1;
            watches[i].last = v;
            plat_log("STATE %s %d", watches[i].name, v);
        }
    }
}

static void test_apply_input(void) {
    test_watch();
    int i;
    /* Headless runs have no pads attached: the ports the script uses (always
       port 1) are the scripted ones. On a real Wii the other ports are left
       empty too, as in the original's run and Dolphin's: one game
       recomputes its track locks every frame with two controllers or more
       (shell_update), and the test's unlock was undone at once with the
       three the Wii had (2026-12-11). */
    for (i = 0; i < 4; i++) {
        if (!(testPortsUsed & (1 << i))) {
            if (testOnWii) {
                padState[i].connected = 0;
                padState[i].buttons = 0;
                padState[i].stick_x = padState[i].stick_y = 0;
            }
            continue;
        }
        padState[i].connected = 1;
        padState[i].buttons = 0;
        padState[i].stick_x = padState[i].stick_y = 0;
    }
    for (i = 0; i < testCount; i++) {
        const TestEvent *e = &testEvents[i];
        /* ">=": a frame counted at controller reads can step past the exact
           value between two retraces. */
        if (e->kind == 'm' && testFrame >= e->frame && !e->length) {
            testEvents[i].length = 1; /* once */
            testMenuScript = 1;
            menuRequest = 1;
            continue;
        }
        if (e->kind == 'r' && !e->length && testFrame >= e->frame) {
            char path[80], ext[16];
            FILE *f;
            testEvents[i].length = 1; /* once */
            snprintf(ext, sizeof(ext), ".ram%u", e->frame);
            if (file_path(path, ext) && (f = fopen(path, "wb")) != NULL) {
                fwrite((const void *)0x80000000u, 1, N64_RAM_END - 0x80000000u, f);
                fclose(f);
                plat_log("n64rt test: RAM written to %s", path);
            }
            continue;
        }
        if (e->kind == 'q' && testFrame >= e->frame) {
            plat_log("n64rt test: quit");
            quitRequest = QUIT_TO_LOADER;
            continue;
        }
        /* Once, at the first update at or after its frame: the frame count
           can step past the exact value between two updates (as for 'm'),
           and an exact match then never came (Pilotwings 64's save poke). */
        if (e->kind == 'h' && !e->length && testFrame >= e->frame) {
            unsigned int c, w;
            testEvents[i].length = 1; /* once */
            for (c = 0; c < e->value; c += e->buttons) {
                unsigned int h = 2166136261u;
                for (w = c; w < c + e->buttons && w < e->value; w++) h = (h ^ ((volatile unsigned int *)e->addr)[w]) * 16777619u;
                plat_log("PEEKSUM %08x %08x", e->addr + c * 4, h);
            }
            continue;
        }
        if (e->kind == 'e' && !e->length && testFrame >= e->frame) {
            char line[16 + 64 * 9];
            unsigned int w, n = 0;
            testEvents[i].length = 1; /* once */
            for (w = 0; w < e->value; w++)
                n += snprintf(line + n, sizeof(line) - n, " %08x", ((volatile unsigned int *)e->addr)[w]);
            plat_log("PEEK %u %08x:%s", testFrame, e->addr, line);
            continue;
        }
        if (e->kind == 'P' && !e->length && testFrame >= e->frame) {
            unsigned int obj = *(volatile unsigned int *)e->addr;
            testEvents[i].length = 1; /* once */
            if (obj >= 0x80000000u && obj + e->buttons < N64_RAM_END && !(obj & 3)) {
                *(volatile unsigned int *)(obj + e->buttons) = e->value;
                plat_log("n64rt test: poke %08x (*%08x + %x) = %08x", obj + e->buttons, e->addr, e->buttons, e->value);
            } else
                plat_log("n64rt test: pokep skipped: %08x holds %08x", e->addr, obj);
            continue;
        }
        if ((e->kind == 'k' || e->kind == 'b') && !e->length && testFrame >= e->frame) {
            testEvents[i].length = 1; /* once */
            if (e->kind == 'b') *(volatile unsigned char *)e->addr = (unsigned char)e->value;
            else *(volatile unsigned int *)e->addr = e->value;
            plat_log("n64rt test: poke %08x = %08x", e->addr, e->value);
            continue;
        }
        /* With clockstep a step can jump over a short press: it counts if
           its window overlaps the step. */
        if (testStepAddr || testSyncMs ? (testFrame < e->frame || testPrevFrame >= e->frame + e->length)
                         : (testFrame < e->frame || testFrame >= e->frame + e->length)) continue;
        if (e->kind == 'p') padState[e->port].buttons |= e->buttons;
        if (e->kind == 't') {
            padState[e->port].stick_x = e->x;
            padState[e->port].stick_y = e->y;
        }
    }
}
#endif

/* Stick deflection from wiiuse's polar form (0 degrees = up, clockwise). */
static void stick_xy(const joystick_t *js, int *x, int *y) {
    float mag = js->mag > 1.0f ? 1.0f : js->mag;
    float ang = js->ang * (3.14159265f / 180.0f);
    if (mag < 0.15f || mag != mag) mag = 0.0f; /* dead zone; NaN when uncalibrated */
    *x = (int)(sinf(ang) * mag * 80.0f);
    *y = (int)(cosf(ang) * mag * 80.0f);
}

/* Controls:
     Classic Controller   stick, A, B, +=Start, ZL/ZR=Z, L, R, right stick or X/Y=C buttons
     Remote + Nunchuk     stick, A, B, Z, +=Start, d-pad=C buttons, C=C-down, 1=L, 2=R
     Remote on its side   d-pad=stick, 2=A, 1=B, +=Start, A=Z, B=C-down, -=C-up
   HOME on any of them opens the settings menu (which can exit to the loader). */
static void scan_wiimote(int chan) {
    u32 type, held;
    unsigned short b = 0;
    int x = 0, y = 0, cx = 0, cy = 0;
    struct expansion_t exp;

    if (WPAD_Probe(chan, &type) != WPAD_ERR_NONE) return;
    held = WPAD_ButtonsHeld(chan);
    if (held & (WPAD_BUTTON_HOME | (type == WPAD_EXP_CLASSIC ? WPAD_CLASSIC_BUTTON_HOME : 0))) menuRequest = 1;

    if (type == WPAD_EXP_CLASSIC) {
        WPAD_Expansion(chan, &exp);
        stick_xy(&exp.classic.ljs, &x, &y);
        stick_xy(&exp.classic.rjs, &cx, &cy);
        if (held & WPAD_CLASSIC_BUTTON_A) b |= N64_A;
        if (held & WPAD_CLASSIC_BUTTON_B) b |= N64_B;
        if (held & (WPAD_CLASSIC_BUTTON_ZL | WPAD_CLASSIC_BUTTON_ZR)) b |= N64_Z;
        if (held & WPAD_CLASSIC_BUTTON_PLUS) b |= N64_START;
        if (held & WPAD_CLASSIC_BUTTON_FULL_L) b |= N64_L;
        if (held & WPAD_CLASSIC_BUTTON_FULL_R) b |= N64_R;
        if (held & WPAD_CLASSIC_BUTTON_UP) b |= N64_DU;
        if (held & WPAD_CLASSIC_BUTTON_DOWN) b |= N64_DD;
        if (held & WPAD_CLASSIC_BUTTON_LEFT) b |= N64_DL;
        if (held & WPAD_CLASSIC_BUTTON_RIGHT) b |= N64_DR;
        if (held & WPAD_CLASSIC_BUTTON_X) b |= N64_CR;
        if (held & WPAD_CLASSIC_BUTTON_Y) b |= N64_CL;
        if (cy > 40) b |= N64_CU;
        if (cy < -40) b |= N64_CD;
        if (cx < -40) b |= N64_CL;
        if (cx > 40) b |= N64_CR;
    } else if (type == WPAD_EXP_NUNCHUK) {
        WPAD_Expansion(chan, &exp);
        stick_xy(&exp.nunchuk.js, &x, &y);
        if (game_options() & N64RT_OPT_NUNCHUK_C_PLAY) {
            if (held & WPAD_BUTTON_A) b |= N64_A | N64_CD;
            if (held & WPAD_BUTTON_B) b |= N64_B | N64_CU;
            if (held & WPAD_NUNCHUK_BUTTON_C) b |= N64_CL;
            if (held & WPAD_NUNCHUK_BUTTON_Z) b |= N64_CR;
            if (held & WPAD_BUTTON_PLUS) b |= N64_START;
            if (held & WPAD_BUTTON_UP) b |= N64_DU;
            if (held & WPAD_BUTTON_DOWN) b |= N64_DD;
            if (held & WPAD_BUTTON_LEFT) b |= N64_DL;
            if (held & WPAD_BUTTON_RIGHT) b |= N64_DR;
            if (held & WPAD_BUTTON_1) b |= N64_L;
            if (held & WPAD_BUTTON_2) b |= N64_R;
            goto nunchuk_done;
        }
        if (held & WPAD_BUTTON_A) b |= N64_A;
        if (held & WPAD_BUTTON_B) b |= N64_B;
        if (held & WPAD_NUNCHUK_BUTTON_Z) b |= N64_Z;
        if (held & WPAD_NUNCHUK_BUTTON_C) b |= N64_CD;
        if (held & WPAD_BUTTON_PLUS) b |= N64_START;
        if (game_options() & N64RT_OPT_DPAD_ONLY) {
            if (held & WPAD_BUTTON_UP) b |= N64_DU;
            if (held & WPAD_BUTTON_DOWN) b |= N64_DD;
            if (held & WPAD_BUTTON_LEFT) b |= N64_DL;
            if (held & WPAD_BUTTON_RIGHT) b |= N64_DR;
        } else {
            if (held & WPAD_BUTTON_UP) b |= N64_CU;
            if (held & WPAD_BUTTON_DOWN) b |= N64_CD;
            if (held & WPAD_BUTTON_LEFT) b |= N64_CL;
            if (held & WPAD_BUTTON_RIGHT) b |= N64_CR;
        }
        if (held & WPAD_BUTTON_1) b |= N64_L;
        if (held & WPAD_BUTTON_2) b |= N64_R;
    nunchuk_done:;
    } else {
        /* Held sideways: the d-pad's "right" points up. */
        if (held & WPAD_BUTTON_RIGHT) y = 80;
        if (held & WPAD_BUTTON_LEFT) y = -80;
        if (held & WPAD_BUTTON_UP) x = -80;
        if (held & WPAD_BUTTON_DOWN) x = 80;
        if (held & WPAD_BUTTON_2) b |= N64_A;
        if (held & WPAD_BUTTON_1) b |= N64_B;
        if (held & WPAD_BUTTON_PLUS) b |= N64_START;
        if (held & WPAD_BUTTON_A) b |= N64_Z;
        if (held & WPAD_BUTTON_B) b |= N64_CD;
        if (held & WPAD_BUTTON_MINUS) b |= N64_CU;
    }

    padState[chan].connected = 1;
    padState[chan].buttons |= b;
    if (x != 0 || y != 0) {
        padState[chan].stick_x = (signed char)x;
        padState[chan].stick_y = (signed char)y;
    }
}

/* Sampled once per retrace on the main thread; the game reads the snapshot. */
static void scan_pads(void) {
    int i;
    u32 connected = PAD_ScanPads();

    for (i = 0; i < 4; i++) {
        u16 held;
        unsigned short b = 0;
        int cx, cy;

        padState[i].connected = (connected >> i) & 1;
        if (!padState[i].connected) {
            padState[i].buttons = 0;
            padState[i].stick_x = 0;
            padState[i].stick_y = 0;
            continue;
        }

        held = PAD_ButtonsHeld(i);
        if ((held & (PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_TRIGGER_Z)) == (PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_TRIGGER_Z)) menuRequest = 1;
        if (held & PAD_BUTTON_A) b |= N64_A;
        if (held & PAD_BUTTON_B) b |= N64_B;
        if (held & PAD_TRIGGER_Z) b |= N64_Z;
        if (held & PAD_BUTTON_START) b |= N64_START;
        if (held & PAD_BUTTON_UP) b |= N64_DU;
        if (held & PAD_BUTTON_DOWN) b |= N64_DD;
        if (held & PAD_BUTTON_LEFT) b |= N64_DL;
        if (held & PAD_BUTTON_RIGHT) b |= N64_DR;
        if (held & PAD_TRIGGER_L) b |= N64_L;
        if (held & PAD_TRIGGER_R) b |= N64_R;
        if (held & PAD_BUTTON_X) b |= N64_CR;
        if (held & PAD_BUTTON_Y) b |= N64_CL;

        cx = PAD_SubStickX(i);
        cy = PAD_SubStickY(i);
        if (cy > 50) b |= N64_CU;
        if (cy < -50) b |= N64_CD;
        if (cx < -50) b |= N64_CL;
        if (cx > 50) b |= N64_CR;

        padState[i].buttons = b;
        padState[i].stick_x = (signed char)clamp80(PAD_StickX(i));
        padState[i].stick_y = (signed char)clamp80(PAD_StickY(i));
    }

    /* Wii Remotes: remote N feeds the same N64 port as GameCube pad N. */
    WPAD_ScanPads();
    for (i = 0; i < 4; i++) scan_wiimote(i);

}

void plat_read_pads(PlatPad pads[4]) {
    unsigned int lock = plat_lock();
    memcpy(pads, padShared, sizeof(padShared));
    plat_unlock(lock);
}

/* The SD card mount (with a fix for some cards' boot sectors) is shared with
   the launcher: sdmount.c. */
#include "sdmount.h"

/* If the SD driver started but the filesystem would not mount, describe the
   card's boot sector and first FAT sector as the driver reads them: enough to
   tell a driver addressing problem from a format problem. */
static void sd_diagnose(char *diag, int size) {
    static unsigned char sec[512 * 64] ATTRIBUTE_ALIGN(32);
    unsigned int reserved;
    int n, rc, i;
    DvmPartInfo parts[4];
    unsigned nparts;
    DvmDisc *disc;

    memset(sec, 0xEE, 512);
    rc = __io_wiisd.readSectors(0, 1, sec);
    n = snprintf(diag, size, "\nsector 0: rc %d  %02x%02x%02x bps %u spc %u res %u fats %u type %02x%02x%02x%02x%02x%02x%02x%02x sig %02x%02x",
                 rc, sec[0], sec[1], sec[2], sec[11] | (sec[12] << 8), sec[13], sec[14] | (sec[15] << 8), sec[16],
                 sec[0x52], sec[0x53], sec[0x54], sec[0x55], sec[0x56], sec[0x57], sec[0x58], sec[0x59], sec[510], sec[511]);
    n += snprintf(diag + n, size - n, "\nFAT32 label fixes: %d", sdmount_label_fixes());
    reserved = sec[14] | (sec[15] << 8);
    if (rc && reserved) {
        rc = __io_wiisd.readSectors(reserved, 1, sec);
        n += snprintf(diag + n, size - n, "\nFAT sector %u: rc %d  %02x %02x %02x %02x %02x %02x %02x %02x", reserved,
                      rc, sec[0], sec[1], sec[2], sec[3], sec[4], sec[5], sec[6], sec[7]);
    }
    /* Multi-sector reads, as the filesystem cache does them. */
    for (i = 8; i <= 64; i *= 8) {
        memset(sec, 0xEE, sizeof(sec));
        rc = __io_wiisd.readSectors(0, i, sec);
        n += snprintf(diag + n, size - n, "\nread %d sectors: rc %d, first %02x%02x, last sector starts %02x%02x", i, rc,
                      sec[0], sec[1], sec[(i - 1) * 512], sec[(i - 1) * 512 + 1]);
    }
    /* What the volume manager itself sees. */
    disc = dvmDiscCreate(&__io_wiisd);
    if (disc != NULL) {
        nparts = dvmReadPartitionTable(disc, parts, 4, DVM_IDENT_FSTYPE);
        n += snprintf(diag + n, size - n, "\nvolume manager: %u partition(s)", nparts);
        for (i = 0; i < (int)nparts && i < 4; i++) {
            n += snprintf(diag + n, size - n, " [type %u fs %s start %u size %u]", parts[i].type,
                          parts[i].fstype ? parts[i].fstype : "?", (unsigned)parts[i].start_sector,
                          (unsigned)parts[i].num_sectors);
        }
    } else {
        n += snprintf(diag + n, size - n, "\nvolume manager: could not open the disc");
    }
}

static void load_rom(void) {
    unsigned int i;
    FILE *f = NULL;
    long size;
    unsigned char *buf;

    int sdOk = 0, usbOk = 0, tries, err = 0;

    /* Mount the SD card and USB storage explicitly, retrying: on a real Wii
       the SD slot can take a moment to answer after the program starts, and
       fatInitDefault() reports success as soon as any one device mounts. */
    int sdInserted = -1, sdStarted = -1;
    static char diag[1024] = "";
    sdOk = sdmount_sd(&sdStarted, &sdInserted, &tries);
    if (sdOk == 2) plat_log("n64rt: SD card mounted with single-sector reads");
    usbOk = fatMountSimple("usb", &__io_usbstorage);
    if (!sdOk && sdStarted && sdInserted) sd_diagnose(diag, sizeof(diag));
    if (!sdOk && !usbOk) {
        plat_fatal("Could not read the SD card or a USB drive.\nPut your ROM at %s\n"
                   "SD card: driver %s, card %s, %d tries%s",
                   romPaths[0], sdStarted ? "started" : "failed", sdInserted ? "inserted" : "not seen", tries, diag);
    }
    for (i = 0; i < sizeof(romPaths) / sizeof(romPaths[0]) && f == NULL; i++) {
        f = fopen(romPaths[i], "rb");
        if (f == NULL && i == 0) err = errno;
        if (f != NULL) {
            /* The save file sits next to the ROM: hm64.z64 -> hm64.sra */
            size_t n = strlen(romPaths[i]);
            plat_log("n64rt: loading ROM from %s", romPaths[i]);
            if (n < sizeof(savePath) && n > 4) {
                strcpy(savePath, romPaths[i]);
                strcpy(savePath + n - 4, ".sra");
                strcpy(settingsPath, romPaths[i]);
                strcpy(strrchr(settingsPath, '/') + 1, "settings.txt");
                strcpy(reportPath, romPaths[i]);
                strcpy(strrchr(reportPath, '/') + 1, "n64rt-log.txt");
                strcpy(dataDir, romPaths[i]);
                *strrchr(dataDir, '/') = 0;
            }
        }
    }
    if (f == NULL) {
        /* Say what was seen, so a photo of the screen explains the problem. */
        char seen[512];
        int n = 0;
        DIR *d = opendir(N64RT_HOME);
        if (d != NULL) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL && n < (int)sizeof(seen) - 40) {
                if (e->d_name[0] != '.') n += snprintf(seen + n, sizeof(seen) - n, " %s", e->d_name);
            }
            closedir(d);
        } else {
            n = snprintf(seen, sizeof(seen), " (folder not readable: %s)", strerror(errno));
        }
        if (n == 0) snprintf(seen, sizeof(seen), " (empty)");
        plat_fatal("ROM not found.\nPut your big-endian (.z64) ROM at %s\n\n"
                   "SD card: %s (driver %s, card %s, %d tries)   USB: %s\n"
                   "Opening it said: %s\n" N64RT_HOME " contains:%s%s",
                   romPaths[0], sdOk ? "mounted" : "not mounted", sdStarted ? "started" : "failed",
                   sdInserted ? "inserted" : "not seen", tries, usbOk ? "mounted" : "not mounted",
                   strerror(err), seen, diag);
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = memalign(32, size);
    if (buf == NULL) plat_fatal("out of memory for a %ld byte ROM", size);
    if (fread(buf, 1, size, f) != (size_t)size) plat_fatal("could not read the ROM");
    fclose(f);

    /* 0x80371240 is the big-endian N64 header magic. */
    if (size < 0x1000 || buf[0] != 0x80 || buf[1] != 0x37 || buf[2] != 0x12 || buf[3] != 0x40) {
        plat_fatal("ROM is not in big-endian .z64 format (starts %02x%02x%02x%02x)", buf[0], buf[1],
                   buf[2], buf[3]);
    }
    plat_rom = buf;
    plat_rom_size = (unsigned int)size;
}

static void *game_thread(void *arg) {
    (void)arg;
    n64rt_game_main();
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Threads for the libultra layer                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    void (*entry)(void *);
    void *arg;
} ThreadStart;

/* Each game thread's kernel record, for hang reports (where it was when it
   last stopped running: its saved registers). */
#include <tuxedo/thread.h>
static struct {
    lwp_t id;
    KThread *k;
} kthreads[48];

static void *thread_trampoline(void *p) {
    ThreadStart st = *(ThreadStart *)p;
    int i;
    free(p);
    for (i = 0; i < 48; i++)
        if (kthreads[i].k == NULL) {
            kthreads[i].id = LWP_GetSelf();
            kthreads[i].k = KThreadGetSelf();
            break;
        }
    st.entry(st.arg);
    return NULL;
}

#ifdef N64RT_PROFILE
/* Test builds: a sampling profile. At every retrace, the game threads that
   were preempted (runnable, not waiting) are counted by where they were,
   in 64-byte buckets; every 1800 retraces (N64RT_PROFILE_EVERY) the busiest buckets are logged
   (map them with powerpc-eabi-addr2line). Dolphin's timing is not the
   Wii's, but the hot spots are. */
#ifndef N64RT_PROFILE_EVERY
#define N64RT_PROFILE_EVERY 1800 /* retraces per report */
#endif
#define PROF_SLOTS 4096
static struct {
    u32 pc, n;
} prof[PROF_SLOTS];
static u32 profSamples, profIdle;
static struct {
    u32 pc, n;
} profWait[64];
extern void KThreadSwitchTo(void);
static KThread *mainKThread;
static void prof_count(u32 key) {
    u32 h = (key >> 6) & (PROF_SLOTS - 1);
    while (prof[h].n != 0 && prof[h].pc != key) h = (h + 1) & (PROF_SLOTS - 1);
    prof[h].pc = key;
    prof[h].n++;
}
static void profile_sample(void) {
    int i, any = 0;
    /* The main loop too (retraces, the GPU, the log): its pc's bucket
       with bit 0 set, and its caller's (lr) with bit 1. */
    if (mainKThread != NULL && mainKThread != KThreadGetSelf()) {
        u32 pc = mainKThread->ctx.pc;
        if (!(pc >= (u32)KThreadSwitchTo && pc < (u32)KThreadSwitchTo + 0x400)) {
            prof_count((pc & ~0x3Fu) | 1);
            prof_count((mainKThread->ctx.lr & ~0x3Fu) | 2);
        } else {
            /* Waiting: its three callers, exact, in their own table. */
            u32 *sp = (u32 *)mainKThread->ctx.gpr[1];
            int k;
            for (k = 0; k < 6 && (u32)sp >= 0x80000000u && (u32)sp < 0x81800000u && !((u32)sp & 3); k++) {
                u32 *next = (u32 *)sp[0], ra, j;
                if ((u32)next < 0x80000000u || (u32)next >= 0x81800000u) break;
                ra = next[1];
                for (j = 0; j < 64 && profWait[j].n != 0 && profWait[j].pc != ra; j++)
                    ;
                if (j < 64) {
                    profWait[j].pc = ra;
                    profWait[j].n++;
                }
                sp = next;
            }
        }
    }
    for (i = 0; i < 48; i++) {
        KThread *k = kthreads[i].k;
        u32 key, h, pc;
        if (k == NULL || k == KThreadGetSelf()) continue;
        pc = k->ctx.pc;
        /* Switched out by choice (waiting) rather than preempted. */
        if (pc >= (u32)KThreadSwitchTo && pc < (u32)KThreadSwitchTo + 0x400) continue;
        key = pc & ~0x3Fu;
        h = (key >> 6) & (PROF_SLOTS - 1);
        while (prof[h].n != 0 && prof[h].pc != key) h = (h + 1) & (PROF_SLOTS - 1);
        prof[h].pc = key;
        prof[h].n++;
        profSamples++;
        any = 1;
    }
    if (!any) profIdle++;
}
/* The sampler: a thread above every game thread, waking about every
   millisecond, so samples fall anywhere in a frame. */
static void *profile_thread(void *arg) {
    (void)arg;
    for (;;) {
        usleep(997);
        profile_sample();
    }
    return NULL;
}
static void profile_start(void) {
    static lwp_t t;
    LWP_CreateThread(&t, profile_thread, NULL, NULL, 16 * 1024, 120);
}
static void profile_report(void) {
    int shown, i, best;
    plat_log("PROFILE %u samples, %u retraces with no game thread running", profSamples, profIdle);
    for (shown = 0; shown < 700; shown++) {
        best = -1;
        for (i = 0; i < PROF_SLOTS; i++)
            if (prof[i].n != 0 && (best < 0 || prof[i].n > prof[best].n)) best = i;
        if (best < 0) break;
        plat_log("PROFILE %08x %u", (unsigned)prof[best].pc, (unsigned)prof[best].n);
        prof[best].n = 0;
        prof[best].pc = 0;
    }
    for (i = 0; i < 64 && profWait[i].n != 0; i++)
        if (profWait[i].n >= 20) plat_log("PROFILE main waits from %08x %u", (unsigned)profWait[i].pc, (unsigned)profWait[i].n);
    memset(profWait, 0, sizeof(profWait));
    memset(prof, 0, sizeof(prof));
    profSamples = profIdle = 0;
}
#endif

/* Where a game thread was when it last stopped running (0 if unknown, or if
   it is the one asking). */
int plat_thread_where(void *plat, unsigned int *pc, unsigned int *lr) {
    int i;
    for (i = 0; i < 48; i++)
        if (kthreads[i].k != NULL && kthreads[i].id == (lwp_t)plat && kthreads[i].k != KThreadGetSelf()) {
            *pc = kthreads[i].k->ctx.pc;
            *lr = kthreads[i].k->ctx.lr;
            return 1;
        }
    return 0;
}

void *plat_thread_start(void (*entry)(void *), void *arg, int prio) {
    lwp_t t;
    ThreadStart *st = malloc(sizeof(*st));
    st->entry = entry;
    st->arg = arg;
    /* N64 thread stacks are often a few hundred bytes; give every thread a
       real one instead of using the game's. */
    if (LWP_CreateThread(&t, thread_trampoline, st, NULL, 128 * 1024, prio < 1 ? 1 : (prio > 90 ? 90 : prio)) < 0) {
        plat_fatal("could not create a game thread");
    }
    return (void *)t;
}
void *plat_thread_self(void) { return (void *)LWP_GetSelf(); }
void plat_thread_set_prio(void *thread, int prio) {
    LWP_SetThreadPriority((lwp_t)thread, prio < 1 ? 1 : (prio > 90 ? 90 : prio));
}
void plat_thread_stop_self(void) { LWP_SuspendThread(LWP_GetSelf()); }
void plat_thread_suspend(void *thread) { LWP_SuspendThread((lwp_t)thread); }
void plat_thread_resume(void *thread) { LWP_ResumeThread((lwp_t)thread); }
void plat_thread_yield(void) { LWP_YieldThread(); }
unsigned int plat_lock(void) { return IRQ_Disable(); }
void plat_unlock(unsigned int state) { IRQ_Restore(state); }
void *plat_waitq_new(void) {
    lwpq_t q = LWP_TQUEUE_NULL;
    /* libogc has a few dozen of these: running out is a runtime bug. */
    if (LWP_InitQueue(&q) < 0) plat_report("n64rt: out of thread wait queues (LWP_InitQueue failed)");
    return (void *)q;
}
void plat_waitq_sleep(void *q) { LWP_ThreadSleep((lwpq_t)q); }
void plat_waitq_wake_all(void *q) { LWP_ThreadBroadcast((lwpq_t)q); }

/* ------------------------------------------------------------------ */
/* Diagnostic log                                                       */
/* ------------------------------------------------------------------ */

void plat_report(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    FILE *f;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    plat_log("%s", buf);
    if (!reportPath[0]) return;
#ifdef N64RT_SCREENSHOTS
    if (in_lockup_report()) return; /* the card may be what is stuck */
#endif
    f = fopen(reportPath, "a");
    if (f != NULL) {
        fprintf(f, "%s\n", buf);
        fclose(f);
    }
}

/* ------------------------------------------------------------------ */
/* Save file                                                            */
/* ------------------------------------------------------------------ */

/* savePath with its extension replaced: hm64.sra -> hm64.mpk */
static int file_path(char *out, const char *ext) {
    char *dot;
    if (!savePath[0] || strlen(savePath) + strlen(ext) >= sizeof(savePath)) return 0;
    strcpy(out, savePath);
    dot = strrchr(out, '.');
    strcpy(dot ? dot : out + strlen(out), ext);
    return 1;
}

static unsigned int load_path(const char *path, void *buf, unsigned int size) {
    unsigned int got = 0;
    FILE *f = path[0] ? fopen(path, "rb") : NULL;
    if (f != NULL) {
        got = (unsigned int)fread(buf, 1, size, f);
        fclose(f);
    }
    return got;
}

static void store_path(const char *path, const void *all, unsigned int total, unsigned int offset, unsigned int size) {
    FILE *f;
    int ok = 0;
    if (!path[0]) return;
    f = fopen(path, "r+b");
    if (f != NULL) {
        /* Existing file: rewrite only the part that changed. */
        fseek(f, 0, SEEK_END);
        if ((unsigned int)ftell(f) == total && fseek(f, offset, SEEK_SET) == 0) {
            ok = fwrite((const char *)all + offset, 1, size, f) == size;
        }
        ok = (fclose(f) == 0) && ok;
    }
    if (!ok) {
        f = fopen(path, "wb");
        if (f != NULL) {
            ok = fwrite(all, 1, total, f) == total;
            ok = (fclose(f) == 0) && ok;
        }
    }
    plat_log("n64rt: save file %s: %u bytes at 0x%x %s", path, size, offset,
             ok ? "written" : "COULD NOT BE WRITTEN");
}

/* Save writes are gathered and written to the card once the game has stopped
   writing for a moment (SAVE_FLUSH_RETRACES), and before leaving. Games that
   save a few bytes at a time (Dr. Mario 64 writes EEPROM 8 bytes per call)
   otherwise wait for an SD card write per block: "Now saving" stayed up for
   seconds. */
#define SAVE_FLUSH_RETRACES 15
static const void *saveAll;
static unsigned int saveTotal, saveLo, saveHi, saveLastRetrace;
static volatile int saveDirty;

static void save_flush(void) {
    unsigned int lock = plat_lock(), lo, hi;
    if (!saveDirty) {
        plat_unlock(lock);
        return;
    }
    lo = saveLo;
    hi = saveHi;
    saveDirty = 0;
    plat_unlock(lock);
    store_path(savePath, saveAll, saveTotal, lo, hi - lo);
}

unsigned int plat_save_load(void *buf, unsigned int size) {
    save_flush();
    return load_path(savePath, buf, size);
}
void plat_save_store(const void *all, unsigned int total, unsigned int offset, unsigned int size) {
    unsigned int lock;
    if (saveDirty && (saveAll != all || saveTotal != total)) save_flush();
    lock = plat_lock();
    if (!saveDirty) {
        saveLo = offset;
        saveHi = offset + size;
    } else {
        if (offset < saveLo) saveLo = offset;
        if (offset + size > saveHi) saveHi = offset + size;
    }
    saveAll = all;
    saveTotal = total;
    saveLastRetrace = totalRetraces;
    saveDirty = 1;
    plat_unlock(lock);
}
unsigned int plat_file_load(const char *ext, void *buf, unsigned int size) {
    char path[sizeof(savePath)];
    return file_path(path, ext) ? load_path(path, buf, size) : 0;
}
void plat_file_store(const char *ext, const void *all, unsigned int total, unsigned int offset, unsigned int size) {
    char path[sizeof(savePath)];
    if (file_path(path, ext)) store_path(path, all, total, offset, size);
}

/* Test builds: the pak as it is written, 64 bytes a log line ("PAKDUMP
   <offset> <hex>"), the whole pak when it is loaded, then each range a
   flush writes. run-tests.sh rebuilds from them the pak a run ended with,
   for a test that starts from it ("pak from"): the SD card image is no use
   for that, as Dolphin is stopped, not shut down, and keeps the last write
   to the image in its own buffer (the backup copy of Hot Wheels' save was
   missing its last bytes). */
void plat_pak_dump(const unsigned char *pak, unsigned int lo, unsigned int hi) {
#ifdef N64RT_SCREENSHOTS
    static const char hex[] = "0123456789abcdef";
    char line[2 * 64 + 1];
    unsigned int at, i;
    if (!testPak) return;
    for (at = lo & ~63u; at < hi; at += 64) {
        for (i = 0; i < 64; i++) {
            line[2 * i] = hex[pak[at + i] >> 4];
            line[2 * i + 1] = hex[pak[at + i] & 15];
        }
        line[128] = 0;
        plat_log("PAKDUMP %04x %s", at, line);
    }
#else
    (void)pak; (void)lo; (void)hi;
#endif
}

/* The game's clock: the Wii's time base (60.75 MHz) plus clockShift, as N64
   count cycles. clockShift grows by the time a test's fast-forward skips,
   and shrinks by the time a test on the Wii spends sending a screenshot or
   its log (clock_hold: the clock stands still meanwhile, so a game whose
   cutscenes follow the clock, as Perfect Dark's do, is not further on at
   the next frame). */
static volatile unsigned long long clockShift, clockHeldAt;
static unsigned long long bootTicks; /* the time base at the start of main */
static volatile int clockHeld;
static unsigned long long game_ticks(void) { return clockHeld ? clockHeldAt : gettime() + clockShift; }
#ifdef N64RT_SCREENSHOTS
static void clock_hold(void) {
    clockHeldAt = gettime() + clockShift;
    clockHeld = 1;
}
static void clock_release(void) {
    clockShift = clockHeldAt - gettime(); /* modulo 2^64: may "go negative" */
    clockHeld = 0;
}
#endif
/* refClock: 48681812 / 46875000 times as fast (12170453 / 11718750), counted
   from the start of main so the product stays within 64 bits. */
unsigned int plat_count(void) {
    if (refClock) return (unsigned int)((game_ticks() - bootTicks) * 12170453ULL / 15187500ULL);
    return (unsigned int)(game_ticks() * 46875ULL / 60750ULL);
}
/* The N64's clock (osGetTime) starts at power-on; the Wii's time base is
   set from the real-time clock at boot (years since 2000), so it counts
   from the start of main. Hot Wheels Turbo Racing keeps milliseconds in
   signed 32-bit numbers: past 2^31 its race timer went negative and every
   free explosion slot came alive. */
unsigned long long plat_time(void) {
    if (refClock) return (game_ticks() - bootTicks) * 12170453ULL / 15187500ULL;
    return (game_ticks() - bootTicks) * 46875ULL / 60750ULL;
}
volatile int n64rt_fast_forward;
void plat_sleep_us(unsigned int us) {
    /* Fast-forward: the sleep is on the game's clock, which jumps ahead
       while every game thread waits. */
    if (n64rt_fast_forward) {
        unsigned long long end = game_ticks() + (unsigned long long)us * 6075ULL / 100ULL;
        while (n64rt_fast_forward && game_ticks() < end) usleep(100);
        return;
    }
    usleep(us);
}

/* A Controller Pak in controller 1 (the pak image is one file, like an
   emulator's for its first controller). Test runs have none unless the script
   asks for one ("pak"), as the reference emulator has none. */
/* Rumble: 0 off; 1 a Rumble Pak in every controller except where the
   Controller Pak is (controller 1, in a game that saves to one); 2 in every
   controller, controller 1 included (no Controller Pak). A game whose own
   saves are elsewhere (N64RT_PAK_OPTIONAL: Perfect Dark, Diddy Kong Racing)
   starts with 2. Test runs start with 0: the reference emulator has no
   Rumble Pak. */
#if defined(N64RT_SCREENSHOTS)
static int rumbleSetting = 0;
#elif defined(N64RT_PAK_OPTIONAL)
static int rumbleSetting = 2;
#else
static int rumbleSetting = 1;
#endif
__attribute__((weak)) int n64rt_contpak_linked = 0;
static int rumbleUsed;                     /* the game has looked for a Rumble Pak */
static volatile unsigned char motorWant[4]; /* by N64 controller, set by the game */
static unsigned char motorOn[4];            /* by Wii controller number, as applied */

int plat_pak_present(int channel) {
#ifdef N64RT_SCREENSHOTS
    if (!testPak) return 0;
#endif
    return channel == 0 && rumbleSetting != 2;
}

void plat_rumble_used(void) { rumbleUsed = 1; }

int plat_rumble_present(int channel) {
    if (rumbleSetting == 0 || channel < 0 || channel > 3) return 0;
    return !(n64rt_contpak_linked && plat_pak_present(channel));
}

void plat_rumble(int channel, int on) {
    if (channel >= 0 && channel < 4) motorWant[channel] = on && rumbleSetting != 0;
}

/* osViBlack: asked for by the game's thread, carried out by the main loop at
   the next retrace (VIDEO_SetBlack only blanks the output: the frames, and
   plat_gfx_read_shown, are untouched). Not while the settings menu shows. */
static volatile int viBlackWant;
static int viBlackOn;
void plat_vi_black(int on) { viBlackWant = on; }
int plat_vi_black_shown(void) { return viBlackOn; }
static void apply_vi_black(void) {
    if (viBlackWant == viBlackOn || plat_menu_showing) return;
    viBlackOn = viBlackWant;
    VIDEO_SetBlack(viBlackOn ? true : false);
    VIDEO_Flush();
}

/* Once per retrace on the main thread (libogc's pad calls are not for the
   game's threads): each Wii controller's motor runs while the N64 controller
   it plays wants it, and never while the settings menu is open. */
static void apply_motors(int allOff) {
    int i, want[4] = { 0, 0, 0, 0 };
    if (!allOff)
        for (i = 0; i < 4; i++)
            if (motorWant[i]) want[padSource[i]] = 1;
    for (i = 0; i < 4; i++) {
        if (want[i] == motorOn[i]) continue;
        motorOn[i] = (unsigned char)want[i];
        PAD_ControlMotor(i, want[i] ? PAD_MOTOR_RUMBLE : PAD_MOTOR_STOP_HARD);
        WPAD_Rumble(i, want[i]);
#ifdef N64RT_SCREENSHOTS
        plat_log("n64rt test: rumble %d %s", i, want[i] ? "on" : "off");
#endif
    }
}

#ifdef N64RT_SCREENSHOTS
/* Test builds: exercise the save-file code against a scratch file (create,
   partial rewrite, read back), since scripted runs never reach an in-game save. */
static void save_selftest(void) {
    static unsigned char a[0x8000], b[0x8000];
    char keep[sizeof(savePath)];
    unsigned int i, got;
    strcpy(keep, savePath);
    snprintf(savePath, sizeof(savePath), "%s/selftest.sra", dataDir);
    remove(savePath);
    for (i = 0; i < sizeof(a); i++) a[i] = (unsigned char)(i * 7 + (i >> 8));
    plat_save_store(a, sizeof(a), 0x1000, 0x1000); /* no file yet: writes it all */
    for (i = 0x3000; i < 0x3100; i++) a[i] ^= 0xFF;
    plat_save_store(a, sizeof(a), 0x3000, 0x100); /* partial rewrite */
    got = plat_save_load(b, sizeof(b));
    plat_log("n64rt test: save self-test %s (%u bytes read back)",
             got == sizeof(a) && memcmp(a, b, sizeof(a)) == 0 ? "PASSED" : "FAILED", got);
    remove(savePath);
    strcpy(savePath, keep);
}
#endif

/* ------------------------------------------------------------------ */
/* Audio output                                                         */
/* ------------------------------------------------------------------ */

/* Two buffers played alternately by the audio DMA. When one starts playing,
   the other is queued to follow it and the audio thread refills it. */
#define AUDIO_FRAMES 512
static short audioBuf[2][AUDIO_FRAMES * 2] ATTRIBUTE_ALIGN(32);
static volatile int audioQueued;
static volatile int audioFill = -1;
static lwpq_t audioQueue;
static lwp_t audioThread;

static void audio_dma_callback(void) {
    int next = audioQueued ^ 1;
    AUDIO_InitDMA((u32)audioBuf[next], sizeof(audioBuf[next]));
    audioQueued = next;
    audioFill = next;
    LWP_ThreadSignal(audioQueue);
}

static void *audio_thread(void *arg) {
    unsigned int blocks = 0;
    int peak = 0;
    (void)arg;
    for (;;) {
        int which, i;
        u32 level = IRQ_Disable();
        while (audioFill < 0) LWP_ThreadSleep(audioQueue);
        which = audioFill;
        audioFill = -1;
        IRQ_Restore(level);

        if (audioPaused || n64rt_fast_forward) {
            /* Settings menu: music frozen. Fast-forward: the main loop
               plays the sound out silently, one retrace's worth at each. */
            memset(audioBuf[which], 0, sizeof(audioBuf[which]));
        } else {
            n64rt_audio_render(audioBuf[which], AUDIO_FRAMES);
        }
        /* The mixer writes left first; the audio DMA plays right first (as
           Nintendo's own DSP code writes it, RLRL...), so swap each pair. */
        for (i = 0; i < AUDIO_FRAMES * 2; i += 2) {
            short l = audioBuf[which][i];
            int a = l < 0 ? -l : l, b = audioBuf[which][i + 1];
            if (b < 0) b = -b;
            if (a > peak) peak = a;
            if (b > peak) peak = b;
            audioBuf[which][i] = audioBuf[which][i + 1];
            audioBuf[which][i + 1] = l;
        }
        DCFlushRange(audioBuf[which], sizeof(audioBuf[which]));
        if (++blocks % 250 == 0) { /* every 4 seconds */
            plat_log("n64rt audio: block %u, peak %d, %d voices", blocks, peak,
                     n64rt_audio_active_voices());
#ifdef N64RT_SCREENSHOTS
            /* (Not every sound library's part of the runtime counts them.) */
            extern unsigned int n64rt_audio_gaps(unsigned int *samples) __attribute__((weak));
            unsigned int dry = 0, gaps = n64rt_audio_gaps ? n64rt_audio_gaps(&dry) : 0;
            if (gaps != 0 && peak > 0)
                plat_log("n64rt audio: %u gaps in the last 250 blocks, %u of %u samples", gaps, dry, 250u * AUDIO_FRAMES);
#endif
            peak = 0;
        }
    }
    return NULL;
}

static void audio_init(void) {
    AUDIO_Init(NULL);
    AUDIO_SetDSPSampleRate(AI_SAMPLERATE_32KHZ);
    memset(audioBuf, 0, sizeof(audioBuf));
    DCFlushRange(audioBuf, sizeof(audioBuf));
    LWP_InitQueue(&audioQueue);
    /* Above the retrace thread: mixing must never wait for rendering. */
    if (LWP_CreateThread(&audioThread, audio_thread, NULL, NULL, 64 * 1024, 110) < 0) {
        plat_fatal("could not create audio thread");
    }
    AUDIO_RegisterDMACallback(audio_dma_callback);
    AUDIO_InitDMA((u32)audioBuf[0], sizeof(audioBuf[0]));
    AUDIO_StartDMA();
}

/* ------------------------------------------------------------------ */
/* Settings                                                             */
/* ------------------------------------------------------------------ */

/* Optional sd:/n64wii/hm64/settings.txt (next to the ROM), one setting per line:
       video=240p       N64-style 240-line progressive signal, for CRT TVs
                        (not in games the N64 showed in 480i: N64RT_NO_240P),
                        its edges smoothed
       video=240p-sharp the same without the smoothing
       video=auto       the console's own video mode (default)
       aspect=auto      4:3 picture; bars at the sides if the console is set
                        to 16:9 (default)
       aspect=4:3       always add the side bars
       aspect=stretch   always fill the screen
       speed=original   30 game steps a second, as on the N64 (default)
       speed=double     60 game steps a second: everything moves twice as fast
     In games that offer them (n64rt_game_options):
       split=smooth     split screen at the one-player frame rate
       split=original   fewer pictures a second, as on the N64 (default)
       draw=far         scenery and objects drawn further away
       draw=original    as on the N64 (default)
     In every game (experimental):
       fps=60           in-between pictures: a 30 or 20 frames a second game
                        is shown at 60, one retrace later (gfx_f3dex2.c)
       fps=original     as on the N64 (default) */
/* Defined by the games that offer options; read through a weak reference so
   that a default here cannot be folded in as 0. */
extern const int n64rt_game_options __attribute__((weak));
static int game_options(void) { return &n64rt_game_options != 0 ? n64rt_game_options : 0; }
volatile int n64rt_opt_smooth_split;
volatile int n64rt_opt_far_draw;
volatile int n64rt_opt_interp;
static int want240p; /* 1 = smooth (drawn with twice the lines, gfx_gx.c), 2 = sharp */
/* N64RT_NO_240P: a game the N64 showed in 480i (its video mode is
   interlaced) is not offered 240p, which would drop half its lines. */
#ifdef N64RT_NO_240P
#define CAN_240P 0
#else
#define CAN_240P 1
#endif
static int fullSpeed;
static int aspectSetting; /* 0 auto, 1 always side bars, 2 stretch */
static GXRModeObj *preferredMode;

static void apply_aspect(void) {
    wii_pillarbox = aspectSetting == 1 ||
                    (aspectSetting == 0 && CONF_GetAspectRatio() == CONF_ASPECT_16_9);
}

/* Test runs on a real Wii: the card's settings.txt is the player's (240p,
   60 fps, double speed...), and the runs in Dolphin have none of it: back
   to the settings those use (run-tests.sh writes aspect=stretch); a test's
   "set" lines come after. The settings menu saves to settings-test.txt. */
static void test_settings(void) {
    want240p = 0;
    fullSpeed = 0;
    aspectSetting = 2;
    n64rt_opt_smooth_split = 0;
    n64rt_opt_far_draw = 0;
    n64rt_opt_interp = 0;
    rumbleSetting = 0;
    apply_aspect();
    if (strrchr(settingsPath, '/') != NULL && strlen(settingsPath) + 6 < sizeof(settingsPath))
        strcpy(strrchr(settingsPath, '/') + 1, "settings-test.txt");
    plat_log("n64rt test: the card's settings.txt left out (video auto, aspect stretch, speed and fps original)");
}

/* One line of settings.txt (also a test script's "set" line). */
static void apply_setting(const char *line) {
            if (strcmp(line, "video=240p") == 0) want240p = CAN_240P;
            else if (strcmp(line, "video=240p-sharp") == 0) want240p = CAN_240P ? 2 : 0;
            else if (strcmp(line, "video=auto") == 0) want240p = 0;
            else if (strcmp(line, "speed=double") == 0) fullSpeed = 1;
            else if (strcmp(line, "speed=original") == 0) fullSpeed = 0;
            else if (strcmp(line, "aspect=4:3") == 0) aspectSetting = 1;
            else if (strcmp(line, "aspect=stretch") == 0) aspectSetting = 2;
            else if (strcmp(line, "aspect=auto") == 0) aspectSetting = 0;
            else if (strcmp(line, "split=smooth") == 0) n64rt_opt_smooth_split = 1;
            else if (strcmp(line, "split=original") == 0) n64rt_opt_smooth_split = 0;
            else if (strcmp(line, "draw=far") == 0) n64rt_opt_far_draw = 1;
            else if (strcmp(line, "draw=original") == 0) n64rt_opt_far_draw = 0;
            else if (strcmp(line, "rumble=off") == 0) rumbleSetting = 0;
            else if (strcmp(line, "rumble=on") == 0) rumbleSetting = 1;
            else if (strcmp(line, "rumble=all") == 0) rumbleSetting = 2;
            else if (strcmp(line, "fps=60") == 0) n64rt_opt_interp = 1;
            else if (strcmp(line, "fps=original") == 0) n64rt_opt_interp = 0;
            else if (strcmp(line, "fps=60-mid") == 0) {
                /* tests: screenshots show the in-between pictures */
                extern int plat_test_shot_mid;
                n64rt_opt_interp = plat_test_shot_mid = 1;
            }
            else if (strcmp(line, "fps=60-check") == 0) {
                /* tests: four pictures a screenshot (gfx_gx.c, check_begin) */
                extern int plat_test_shot_mid;
                n64rt_opt_interp = 1;
                plat_test_shot_mid = 2;
            }
            else if (line[0] && line[0] != '#') plat_log("n64rt: settings: ignoring \"%s\"", line);
}

static void load_settings(void) {
    char line[64];
    FILE *f;

    f = settingsPath[0] ? fopen(settingsPath, "r") : NULL;
#ifdef N64RT_SCREENSHOTS
    /* A test over the network does not use the player's settings (see
       test_settings), nor show them at start-up. */
    if (f != NULL && netSpec[0]) {
        fclose(f);
        f = NULL;
    }
#endif
    if (f != NULL) {
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            apply_setting(line);
        }
        fclose(f);
    }
    apply_aspect();
    plat_log("n64rt: video %s, %s", want240p == 2 ? "240p-sharp" : want240p ? "240p" : "auto",
             wii_pillarbox ? "4:3 with side bars" : "full width");
}

static void save_settings(void) {
    static const char *const aspects[] = { "auto", "4:3", "stretch" };
    FILE *f = settingsPath[0] ? fopen(settingsPath, "w") : NULL;
    if (f == NULL) {
        plat_log("n64rt: settings could not be saved");
        return;
    }
    fprintf(f, "video=%s\naspect=%s\nspeed=%s\nfps=%s\n", want240p == 2 ? "240p-sharp" : want240p ? "240p" : "auto", aspects[aspectSetting],
            fullSpeed ? "double" : "original", n64rt_opt_interp ? "60" : "original");
    if (game_options() & N64RT_OPT_SMOOTH_SPLIT)
        fprintf(f, "split=%s\n", n64rt_opt_smooth_split ? "smooth" : "original");
    if (game_options() & N64RT_OPT_FAR_DRAW) fprintf(f, "draw=%s\n", n64rt_opt_far_draw ? "far" : "original");
    if (rumbleUsed) {
        static const char *const rumbles[] = { "off", "on", "all" };
        fprintf(f, "rumble=%s\n", rumbles[rumbleSetting]);
    }
    fclose(f);
}

int plat_smooth_240p(void) { return want240p == 1; }

/* Switch between the console's own mode and the single-field ("double
   strike") 240-line mode for this TV system. */
static void apply_video_mode(void) {
    GXRModeObj *m = preferredMode;
    if (want240p) {
        switch (preferredMode->viTVMode >> 2) {
            case VI_PAL: m = &TVPal264Ds; break;
            case VI_MPAL: m = &TVMpal240Ds; break;
            case VI_EURGB60: m = &TVEurgb60Hz240Ds; break;
            default: m = &TVNtsc240Ds; break;
        }
    }
    if (m == wii_rmode) return;
    wii_rmode = m;
    VIDEO_SetBlack(true);
    VIDEO_Configure(m);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    VIDEO_WaitVSync();
    VIDEO_SetBlack(false);
    VIDEO_Flush();
}

/* ------------------------------------------------------------------ */
/* Settings menu                                                        */
/* ------------------------------------------------------------------ */

/* Opened with HOME on a Wii Remote or Classic Controller, or L + R + Z on a
   GameCube pad. The game and its music are frozen while it is open. Changes
   are applied on closing and written to settings.txt. */
void plat_gfx_mode_changed(void);
#ifdef N64RT_SCREENSHOTS
void plat_gfx_dump_xfb(const unsigned char *xfb, unsigned int label);
#endif

enum { MENU_VIDEO, MENU_ASPECT, MENU_SPEED, MENU_FPS, MENU_SPLIT, MENU_DRAW, MENU_RUMBLE, MENU_RESUME, MENU_EXIT,
       MENU_COUNT };

/* Items this game shows (the speed and the game's own options are optional). */
static int menu_shown(int i) {
    if (i == MENU_SPEED) return n64rt_has_speed_setting;
    if (i == MENU_SPLIT) return (game_options() & N64RT_OPT_SMOOTH_SPLIT) != 0;
    if (i == MENU_DRAW) return (game_options() & N64RT_OPT_FAR_DRAW) != 0;
    if (i == MENU_RUMBLE) return rumbleUsed; /* games that look for a Rumble Pak */
    return 1;
}

static void menu_draw(int sel) {
    static const char *const aspects[] = { "Auto (side bars on 16:9 TVs)", "4:3, always side bars",
                                           "Stretch to fill the screen" };
    const char *values[MENU_COUNT];
    static const char *const labels[MENU_COUNT] = { "Video output", "Picture shape", "Game speed", "Frame rate",
                                                    "Split screen", "Draw distance", "Rumble",
                                                    "Back to the game", "Exit to the loader" };
    int i, row = 4;
    values[MENU_VIDEO] = want240p == 2 ? "240p, sharp (for CRT TVs)"
                       : want240p ? "240p (N64-style, for CRT TVs)"
                       : CAN_240P ? "Console setting (480i / 480p / 576i)" : "Console setting (480i on the N64: no 240p)";
    values[MENU_ASPECT] = aspects[aspectSetting];
    values[MENU_SPEED] = fullSpeed ? "Double (60 steps a second)" : "Original (30 steps a second)";
    values[MENU_FPS] = n64rt_opt_interp ? "60 (in-between pictures, experimental)" : "Original";
    values[MENU_SPLIT] = n64rt_opt_smooth_split ? "Smooth (the one-player frame rate)" : "Original (fewer pictures a second)";
    values[MENU_DRAW] = n64rt_opt_far_draw ? "Far" : "Original";
    values[MENU_RUMBLE] = rumbleSetting == 0 ? "Off"
                        : !n64rt_contpak_linked ? "On"
                        : rumbleSetting == 1 ? "On (not controller 1: it has the Controller Pak)"
                        : "On, controller 1 too (no Controller Pak)";
    values[MENU_RESUME] = values[MENU_EXIT] = "";

    printf("\x1b[2J\x1b[2;4HSettings\n");
    for (i = 0; i < MENU_COUNT; i++) {
        if (!menu_shown(i)) continue;
        if (i == MENU_RESUME) row++; /* a gap before the actions */
        printf("\x1b[%d;4H%s %-18s %s", row++, i == sel ? ">" : " ", labels[i], values[i]);
    }
    printf("\x1b[%d;4HUp/Down: choose    A: change    B: back to the game", row + 1);
    if (sel == MENU_SPEED) {
        printf("\x1b[%d;4HDouble runs the whole game twice as fast, not just smoother.", row + 3);
    } else if (sel == MENU_FPS) {
        printf("\x1b[%d;4H60 adds pictures between the game's own, for smoother motion.", row + 3);
        printf("\x1b[%d;4HThe game runs at its usual speed; the picture is 1/60 s later.", row + 4);
    } else if (sel == MENU_SPLIT) {
        printf("\x1b[%d;4HThe N64 drew fewer pictures a second in split screen (15 or 20);", row + 3);
        printf("\x1b[%d;4HSmooth draws 30. The game runs at the same speed either way.", row + 4);
    } else if (sel == MENU_DRAW) {
        printf("\x1b[%d;4HFar draws scenery and objects further ahead (less pop-in).", row + 3);
    } else if (sel == MENU_RUMBLE && n64rt_contpak_linked) {
        printf("\x1b[%d;4HOn the N64 a controller held a Rumble Pak or a Controller Pak.", row + 3);
        printf("\x1b[%d;4HThis game can save to the Controller Pak in controller 1; rumble", row + 4);
        printf("\x1b[%d;4Hthere too takes it out (its saves come back when set back).", row + 5);
    }
    fflush(stdout);
}

static void run_menu(void) {
    int sel = 0, prev = ~0, open = 1, frames = 0;
    int w = wii_rmode->fbWidth, h = wii_rmode->xfbHeight;
    void *fb = menuXfb;

    plat_menu_showing = 1;
    audioPaused = 1;
    apply_motors(1);
    if (viBlackOn) { /* the menu shows even while the game has the screen black */
        viBlackOn = 0;
        VIDEO_SetBlack(false);
    }
    VIDEO_ClearFrameBuffer(wii_rmode, fb, COLOR_BLACK);
    console_init(fb, 16, 16, w - 32, h - 32, w * VI_DISPLAY_PIX_SZ);
    consoleOn = 1;
    VIDEO_SetNextFramebuffer(fb);
    VIDEO_Flush();
    menu_draw(sel);

    while (open && quitRequest == QUIT_NONE) {
        int i, now = 0, pressed;
        VIDEO_WaitVSync();
        scan_pads();
        for (i = 0; i < 4; i++) {
            if (!padState[i].connected) continue;
            /* Up and down: the stick, the d-pad, or C-up/C-down (a Wii
               Remote's d-pad when a Nunchuk is plugged in). */
            unsigned short cu = (game_options() & N64RT_OPT_NUNCHUK_C_PLAY) ? 0 : N64_CU; /* there A is C-down */
            unsigned short cd = cu ? N64_CD : 0;
            if (padState[i].stick_y > 40 || (padState[i].buttons & (N64_DU | cu))) now |= 1;
            if (padState[i].stick_y < -40 || (padState[i].buttons & (N64_DD | cd))) now |= 2;
            if (padState[i].buttons & (N64_A | N64_START)) now |= 4;
            if (padState[i].buttons & N64_B) now |= 8;
        }
#ifdef N64RT_SCREENSHOTS
        if (testMenuScript) {
            /* down, change (240p), down, change (aspect), down, change (speed),
               screenshot, then change video back and close */
            static const struct { int at, keys; } seq[] = { { 20, 4 }, { 40, 2 }, { 60, 4 }, { 80, 2 },
                                                           { 100, 4 }, { 160, 1 }, { 180, 1 }, { 200, 4 },
                                                           { 220, 8 } };
            unsigned k;
            now = 0;
            for (k = 0; k < sizeof(seq) / sizeof(seq[0]); k++)
                if (frames >= seq[k].at && frames < seq[k].at + 4) now = seq[k].keys;
            if (frames == 130) {
                consoleOn = 0; /* keep the dump's own log lines off the screen */
                plat_gfx_dump_xfb((const unsigned char *)fb, 900001);
                consoleOn = 1;
            }
        }
#endif
        (void)frames;
        frames++;
        if (prev == ~0) prev = now; /* ignore whatever was held when the menu opened */
        pressed = now & ~prev;
        prev = now;
        if (!pressed) continue;

        if (pressed & 1) {
            do sel = (sel + MENU_COUNT - 1) % MENU_COUNT;
            while (!menu_shown(sel));
        }
        if (pressed & 2) {
            do sel = (sel + 1) % MENU_COUNT;
            while (!menu_shown(sel));
        }
        if (pressed & 8) open = 0;
        if (pressed & 4) {
            switch (sel) {
                case MENU_VIDEO: want240p = CAN_240P ? (want240p + 1) % 3 : 0; break;
                case MENU_ASPECT: aspectSetting = (aspectSetting + 1) % 3; break;
                case MENU_SPEED: fullSpeed = !fullSpeed; break;
                case MENU_FPS: n64rt_opt_interp = !n64rt_opt_interp; break;
                case MENU_SPLIT: n64rt_opt_smooth_split = !n64rt_opt_smooth_split; break;
                case MENU_DRAW: n64rt_opt_far_draw = !n64rt_opt_far_draw; break;
                case MENU_RUMBLE:
                    /* off -> on -> (controller 1 too, where it has a Controller Pak) -> off */
                    rumbleSetting = rumbleSetting == 0 ? 1 : rumbleSetting == 1 && n64rt_contpak_linked ? 2 : 0;
                    break;
                case MENU_RESUME: open = 0; break;
                case MENU_EXIT: quitRequest = QUIT_TO_LOADER; break;
            }
        }
        menu_draw(sel);
    }

    save_settings();
    consoleOn = 0;
    apply_aspect();
    apply_video_mode();
    plat_gfx_mode_changed();
    plat_log("n64rt: settings: video %s, aspect %d, speed %s", want240p == 2 ? "240p-sharp" : want240p ? "240p" : "auto", aspectSetting,
             fullSpeed ? "double" : "original");
    menuRequest = 0;
    audioPaused = 0;
    plat_menu_showing = 0;
    /* Back to the game's picture (its next frame would switch anyway). */
    {
        extern void *plat_gfx_last_xfb(void);
        VIDEO_SetNextFramebuffer(plat_gfx_last_xfb());
        VIDEO_Flush();
    }
}

/* ------------------------------------------------------------------ */
/* Game logic watchdog                                                  */
/* ------------------------------------------------------------------ */

/* The game calls its random number generator at least once per logic step,
   so if that state stops changing while retraces keep coming, the game
   thread is stuck. Report what is known and show it.
   A new frame on the screen counts too: Banjo-Kazooie's clock stands still
   in its pause menu, which took a game left paused for 10 s for a frozen
   one (found 2026-12-24). */
extern unsigned int plat_gfx_hang_count(void);
extern unsigned int n64rt_frames_shown;
static int lastRandState;
static unsigned int lastFramesShown;

static void stall_watchdog(void) {
    int i;
    totalRetraces++;
    if (n64rt_rand_state != lastRandState || n64rt_frames_shown != lastFramesShown) {
        lastRandState = n64rt_rand_state;
        lastFramesShown = n64rt_frames_shown;
        stallRetraces = 0;
        return;
    }
    if (++stallRetraces >= 540) {
        extern void n64rt_sample_threads(void) __attribute__((weak));
        if (n64rt_sample_threads) n64rt_sample_threads();
    }
    if (stallRetraces != 600) return;
    plat_report("Game logic stopped: no progress for 10 s (retrace %u, GPU lock-ups so far %u).", totalRetraces,
                plat_gfx_hang_count());
    for (i = 0; i < 4; i++) {
        plat_report("  controller %d: %s, buttons %04x, stick %d,%d", i + 1,
                    padState[i].connected ? "connected" : "not connected", padState[i].buttons, padState[i].stick_x,
                    padState[i].stick_y);
    }
    {
        /* Weak: the libultra shim has threads to report; the NuSystem one
           (Harvest Moon 64) does not define it. */
        extern void n64rt_report_threads(void) __attribute__((weak));
        if (n64rt_report_threads) n64rt_report_threads();
    }
    plat_fatal("The game stopped responding.\n\nA report was written to %s\n"
               "Please send it (or a photo of this screen) to the developer.\n\n"
               "Retrace %u, GPU lock-ups %u, controller 1 %s, buttons %04x",
               reportPath, totalRetraces, plat_gfx_hang_count(), padState[0].connected ? "connected" : "not connected",
               padState[0].buttons);
}

#ifdef N64RT_SCREENSHOTS
/* Test builds: a CPU exception (a crash on real hardware) is logged with
   where it happened, for addr2line, instead of only on libogc's panic
   screen, which headless runs never show. */
#include <tuxedo/ppc/exception.h>
static void test_panic(unsigned exid, PPCContext *ctx) {
    u32 dar, *sp;
    int i;
    __asm__ volatile("mfspr %0, 19" : "=r"(dar));
    plat_log("n64rt crash: exception %u at pc %08x lr %08x (data address %08x, msr %08x)", exid, (unsigned)ctx->pc,
             (unsigned)ctx->lr, (unsigned)dar, (unsigned)ctx->msr);
    plat_log("n64rt crash: r1 %08x r3 %08x r4 %08x r5 %08x r31 %08x ctr %08x thread %08x", (unsigned)ctx->gpr[1],
             (unsigned)ctx->gpr[3], (unsigned)ctx->gpr[4], (unsigned)ctx->gpr[5], (unsigned)ctx->gpr[31],
             (unsigned)ctx->ctr, (unsigned)LWP_GetSelf());
    {
        extern void n64rt_report_current_thread(void) __attribute__((weak));
        if (n64rt_report_current_thread != NULL) n64rt_report_current_thread();
    }
    sp = (u32 *)ctx->gpr[1];
    if ((u32)sp >= 0x80000000u && (u32)sp < 0x817ffff0u && !((u32)sp & 3))
        plat_log("n64rt crash: stack %08x %08x %08x %08x %08x %08x %08x %08x", sp[-4], sp[-3], sp[-2], sp[-1], sp[0],
                 sp[1], sp[2], sp[3]);
    for (i = 0; i < 12 && (u32)sp >= 0x80000000u && (u32)sp < 0x81800000u && !((u32)sp & 3); i++) {
        u32 *next = (u32 *)sp[0];
        if ((u32)next < 0x80000000u || (u32)next >= 0x81800000u) break;
        plat_log("n64rt crash: called from %08x", (unsigned)next[1]);
        sp = next;
    }
    plat_test_sdlog("n64rt crash: end of report", 1); /* test builds: onto the SD card */
    if (testOnWii && *(volatile u32 *)0x80001804 == 0x53545542u && *(volatile u32 *)0x80001808 == 0x48415858u) {
        /* A test on the Wii: after a few seconds, back to the Homebrew
           Channel through its reload stub ("STUBHAXX" at 0x80001804), as
           exit() would, so the next test can be sent (or the launcher's
           batch go on when it is started again). */
        for (i = 0; i < 200000000; i++) __asm__ volatile("nop");
        ((void (*)(void))0x80001800)();
    }
    for (;;) {
    }
}
#endif

#ifdef N64RT_SCREENSHOTS
/* A test on the Wii (over the network, or from the launcher's test batch on
   the card) whose program locks up (Goemon's play test froze
   the Wii in a cutscene, 2026-12-08: even the main loop stopped, so the
   two-minute check in it never ran) goes back to the Homebrew Channel by
   itself: an alarm, which runs on the timer interrupt whatever the threads
   are doing, finds the main loop stuck for 30 s and jumps to the channel's
   reload stub. Only a lock-up with interrupts off gets past it. The log is
   sent once a second (the main loop), so little of it is lost. It watches
   from the program's start: some test programs froze before they had
   connected to the PC (BattleTanx and others: sent right
   after the last one went back to the channel), so until the main loop
   runs it allows 90 s (the network's start-up retries take up to 30). */
static volatile unsigned int mainBeat, mainStarted;
static syswd_t hangAlarm;
/* What the main loop is doing, for the lock-up report. */
static const char *volatile mainStep = "starting";
#define MAIN_STEP(name) (mainStep = (name))
static KThread *mainKThread;

/* The lock-up report (tests over the network): a thread above the main
   loop's priority finds it stuck for 8 s and sends what it was doing, where
   it and the game's threads are, and whether a send to the PC is hanging.
   Network runs had stopped with no word of why (Goemon, Perfect Dark,
   2026-12-11): the alarm below took the Wii back to the Homebrew Channel
   without a line. The log's lock may be held by the stuck send itself, so
   the report goes over a second connection when it is. */
static lwp_t lockupThread = LWP_THREAD_NULL;
static volatile int lockupReporting;
static char lockupBuf[6 * 1024];
static int lockupLen;
static int in_lockup_report(void) { return lockupReporting && LWP_GetSelf() == lockupThread; }
static void lockup_capture(const char *line) {
    int n = strlen(line);
    if (lockupLen + n + 1 >= (int)sizeof(lockupBuf)) return;
    memcpy(lockupBuf + lockupLen, line, n);
    lockupLen += n;
    lockupBuf[lockupLen++] = '\n';
}
static int lockup_send_apart(void) {
    char hello[64];
    s32 sock, off = 0, r;
    snprintf(hello, sizeof(hello), "N64RT-NET REPORT %s\n", N64RT_GAME);
    sock = net_dial(hello);
    if (sock < 0) return 0;
    while (off < lockupLen && (r = net_send(sock, lockupBuf + off, lockupLen - off, 0)) > 0) off += r;
    net_close(sock);
    return off == lockupLen;
}
static void lockup_report(unsigned int seconds) {
    unsigned long long since = netSendSince;
    int i, sent = 0;
    lockupLen = 0;
    lockupReporting = 1;
    plat_log("n64rt lock-up: the main loop has not moved for %u s, at \"%s\" (retrace %u, test frame %u%s%s%s)",
             seconds, mainStep, totalRetraces, testFrame, n64rt_fast_forward ? ", fast-forward" : "",
             plat_gpu_waiting ? ", a thread waits for the GPU" : "", plat_gfx_busy ? ", a task is drawing" : "");
    if (mainKThread != NULL) {
        /* Where it is, and its callers (the stack's back chain). */
        char where[200];
        int n = 0, k;
        u32 *sp = (u32 *)mainKThread->ctx.gpr[1];
        for (k = 0; k < 10 && (u32)sp >= 0x80000000u && (u32)sp < 0x81800000u && !((u32)sp & 3); k++) {
            u32 *next = (u32 *)sp[0];
            if ((u32)next < 0x80000000u || (u32)next >= 0x81800000u || n > (int)sizeof(where) - 12) break;
            n += snprintf(where + n, sizeof(where) - n, " %08x", (unsigned)next[1]);
            sp = next;
        }
        where[n] = 0;
        plat_log("n64rt lock-up: main loop at pc %08x, lr %08x, called from%s", (unsigned)mainKThread->ctx.pc,
                 (unsigned)mainKThread->ctx.lr, n ? where : " (no stack)");
    }
    if (since != 0)
        plat_log("n64rt lock-up: a send to the PC has been waiting %u ms (%u KB sent so far)",
                 (unsigned)((gettime() - since) / 60750ULL), netSentKB);
    else
        plat_log("n64rt lock-up: no send to the PC under way (%u KB sent so far)", netSentKB);
    {
        extern void n64rt_report_threads(void) __attribute__((weak));
        if (n64rt_report_threads) n64rt_report_threads();
    }
    plat_log("n64rt lock-up: end of report");
    lockupReporting = 0;
    /* The log as usual (the PC, the card) if its lock comes free within
       2 s, else a second connection to the PC. */
    for (i = 0; i < 20; i++) {
        if (LWP_MutexTryLock(sdLogLock) == 0) {
            const char *p = lockupBuf, *end = lockupBuf + lockupLen;
            LWP_MutexUnlock(sdLogLock);
            while (p < end) {
                const char *nl = memchr(p, '\n', end - p);
                char line[300];
                int n = (nl ? nl : end) - p;
                if (n >= (int)sizeof(line)) n = sizeof(line) - 1;
                memcpy(line, p, n);
                line[n] = 0;
                p = nl ? nl + 1 : end;
                plat_test_sdlog(line, p >= end);
            }
            sent = 1;
            break;
        }
        usleep(100 * 1000);
    }
    if (!sent && netSpec[0]) lockup_send_apart();
}
static void *lockup_watch(void *arg);
static void lockup_watch_start(void) {
    if (lockupThread == LWP_THREAD_NULL) LWP_CreateThread(&lockupThread, lockup_watch, NULL, NULL, 32 * 1024, 120);
}
static void *lockup_watch(void *arg) {
    unsigned int last = 0, lastSent = 0, still = 0, tick = 0;
    (void)arg;
    for (;;) {
        unsigned int sent;
        unsigned long long since;
        usleep(250 * 1000);
        if (toLauncher == 1) {
            toLauncher = 2;
            test_back_to_launcher(0, "n64rt test: no progress for 15 s; back to the launcher");
        }
        since = netSendSince;
        if (since != 0 && !netClosedByWatch && gettime() - since > 2 * NET_STUCK && netSock >= 0) {
            /* A send IOS held for 4 s, though there was room for it: close
               the socket under it; net_flush_locked connects again. */
            netClosedByWatch = 1;
            net_close(netSock);
        }
        if (++tick % 4) continue; /* the rest once a second */
        if (!mainStarted || sdLogLock == LWP_MUTEX_NULL || fatalShown) continue;
        /* A screenshot takes the main loop several seconds to send (over
           8 s for one game's, 2026-12-11): data going out is
           progress. */
        sent = netSentKB * 1024 + netSentRest;
        if (mainBeat != last || sent != lastSent) {
            last = mainBeat;
            lastSent = sent;
            still = 0;
        } else if (++still == 8) {
            lockup_report(still);
        }
    }
    return NULL;
}
static int hbc_stub(void) {
    return *(volatile u32 *)0x80001804 == 0x53545542u && *(volatile u32 *)0x80001808 == 0x48415858u;
}
static void hang_check(syswd_t alarm, void *arg) {
    static unsigned int last, still;
    (void)alarm;
    (void)arg;
    /* A test of the launcher's batch first tries going back to it (the
       lock-up watch does it: an alarm cannot read the card); the Homebrew
       Channel's stub if that has not happened 15 s later. */
    if (!mainStarted) {
        ++still;
        if (still == 75 && !toLauncher) toLauncher = 1;
        if (still == 90 && hbc_stub()) ((void (*)(void))0x80001800)();
        return;
    }
    if (mainBeat != last) {
        last = mainBeat;
        still = 0;
    } else {
        ++still;
        if (still == 15 && !toLauncher) toLauncher = 1;
        if (still == 30 && hbc_stub()) ((void (*)(void))0x80001800)();
    }
}
static void hang_watch_start(void) {
    struct timespec t = { 1, 0 };
    /* Started by the Homebrew Channel (its reload stub is there), not by
       Dolphin; or by the launcher (also in Dolphin, to try the way back). */
    if (!hbc_stub() && !fromLauncher) return;
    if (SYS_CreateAlarm(&hangAlarm) == 0) SYS_SetPeriodicAlarm(hangAlarm, &t, &t, hang_check, NULL);
}
static void net_flush_now(void) {
    if (netSock < 0 || sdLogLock == LWP_MUTEX_NULL) return;
    LWP_MutexLock(sdLogLock);
    net_flush_locked();
    LWP_MutexUnlock(sdLogLock);
    if (netResumes != netResumesLogged) {
        netResumesLogged = netResumes;
        plat_log("n64rt net: the connection to the PC stalled; a new one took over (%u so far, %u bytes lost)",
                 netResumes, netLost);
    }
}

/* Fast-forward (script line "fastforward <frame>"): the boot, logos and
   menus most tests go through before their first screenshot, at the speed
   of the game's own work. A thread just above the N64 idle threads' level
   gets to run only when every other game thread waits: woken by the main
   loop, it marks the game idle and sleeps again (spinning, it kept out
   Banjo-Kazooie's boot code, which runs at the idle level). The main loop
   then moves the clock to the next retrace and gives it at once instead
   of waiting for the TV. A game busier than a retrace gets its retraces
   as on the TV. */
#define FF_PERIOD 1013513ULL /* Wii ticks a retrace: 60.75 MHz / 59.94 Hz */
static volatile int ffIdle;
static lwpq_t ffQueue;
static unsigned long long ffDue, ffStartTicks, ffSkipped;
/* Checks that could not skip, by reason: never idle, a GPU wait, a task drawing. */
static unsigned int ffBusy, ffGpu, ffDraw;
static unsigned int ffRetraces;
static void *ff_probe(void *arg) {
    (void)arg;
    for (;;) {
        LWP_ThreadSleep(ffQueue);
        if (!n64rt_fast_forward) break;
        ffIdle = 1;
    }
    return NULL;
}
static void ff_start(void) {
    static lwp_t t;
    n64rt_fast_forward = testFfDraw ? 2 : 1;
    ffStartTicks = gettime();
    ffDue = game_ticks();
    LWP_InitQueue(&ffQueue);
    LWP_CreateThread(&t, ff_probe, NULL, NULL, 16 * 1024, 2);
    plat_log("n64rt test: fast-forward to frame %u%s", testFfEnd, testFfDraw ? ", drawing" : "");
}
/* In place of the wait for the TV's retrace. */
static void ff_wait(void) {
    static short buf[2 * 600];
    static unsigned int acc;
    unsigned long long now = game_ticks();
    unsigned int n;
    ffDue += FF_PERIOD;
    if (now > ffDue + FF_PERIOD) ffDue = now; /* far behind: no burst */
    while (now < ffDue) {
        ffIdle = 0;
        LWP_ThreadSignal(ffQueue);
        usleep(100);
        now = game_ticks();
        /* Not while a thread waits for the GPU or draws a task: that time
           passes as in a normal run. */
        if (now >= ffDue) break;
        if (!ffIdle) ffBusy++;
        else if (plat_gpu_waiting) ffGpu++;
        else if (plat_gfx_busy) ffDraw++;
        else {
            ffSkipped += ffDue - now;
            clockShift += ffDue - now;
            now = ffDue;
        }
    }
    ffRetraces++;
    if (ffRetraces == 300 && ffSkipped == 0) {
        /* A game thread that never sleeps (a loop waiting on a variable,
           as the N64 allows): where each one is. Give the loop a
           plat_sleep_us (PORTING.md, "Fast-forward"). */
        extern void n64rt_report_threads(void) __attribute__((weak));
        plat_log("n64rt test: fast-forward has skipped nothing in 300 retraces; the threads:");
        if (n64rt_report_threads) n64rt_report_threads();
    }
    /* A retrace's sound, played out silently (32 kHz). */
    acc += 32000u * 1001u;
    n = acc / 60000u;
    acc %= 60000u;
    n64rt_audio_render(buf, (int)n);
}
static void ff_stop(void) {
    unsigned int ms = (unsigned int)((gettime() - ffStartTicks) / 60750ULL);
    n64rt_fast_forward = 0;
    LWP_ThreadSignal(ffQueue);
    plat_log("n64rt test: fast-forward ended at frame %u: %u retraces (%u s of game time) in %u.%u s, %u s of waiting skipped",
             testFrame, ffRetraces, ffRetraces / 60, ms / 1000, ms % 1000 / 100, (unsigned int)(ffSkipped / 60750000ULL));
    plat_log("n64rt test: fast-forward could not skip: %u times busy, %u waiting for the GPU, %u drawing", ffBusy, ffGpu,
             ffDraw);
}
#endif

int main(int argc, char **argv) {
    lwp_t thread;
    int phase = 0;
#ifdef N64RT_SCREENSHOTS
    {
        int i; /* wiiload's arguments: "n64rt-net=<PC address>:<port>" */
        for (i = 1; i < argc; i++)
            if (strncmp(argv[i], "n64rt-net=", 10) == 0)
                snprintf(netSpec, sizeof(netSpec), "%s", argv[i] + 10);
    }
#else
    (void)argc;
    (void)argv;
#endif

    bootTicks = gettime();
    fromLauncher = dolboot_take_mark();
#ifdef N64RT_SCREENSHOTS
    hang_watch_start();
#endif
#ifdef N64RT_SCREENSHOTS
    PPCExcptCurPanicFn = test_panic;
#endif
#ifdef N64RT_PROFILE
    profile_start();
#endif

    VIDEO_Init();
    PAD_Init();
    WPAD_Init();
    SYS_SetPowerCallback(on_power);
    SYS_SetResetCallback(on_reset);
    WPAD_SetPowerButtonCallback(on_wiimote_power);

    preferredMode = wii_rmode = VIDEO_GetPreferredMode(NULL);
    wii_xfb[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(wii_rmode));
    wii_xfb[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(wii_rmode));
    {
        void *fb = SYS_AllocateFramebuffer(wii_rmode);
        wii_xfb[2] = fb != NULL ? MEM_K0_TO_K1(fb) : NULL;
    }
    menuXfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(wii_rmode));
    console_init(wii_xfb[0], 20, 20, wii_rmode->fbWidth - 20, wii_rmode->xfbHeight - 20,
                 wii_rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    consoleOn = 1;
    VIDEO_Configure(wii_rmode);
    {
        extern void plat_gfx_count_retraces(void);
        plat_gfx_count_retraces();
    }
    VIDEO_SetNextFramebuffer(wii_xfb[0]);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (wii_rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();

    load_rom();
    load_settings();
#ifdef N64RT_SCREENSHOTS
    test_load();
    save_selftest();
#endif

    plat_log("n64rt: Wii platform up, ROM %u bytes at %p", plat_rom_size, plat_rom);
    plat_log("n64rt: program at %p, clearing N64 RAM %08x-%08x", (void *)main,
             N64_RAM_CLEAR_START, N64_RAM_END);
    if ((unsigned long)main < N64_RAM_END) {
        plat_fatal("program is linked inside the N64 RAM range");
    }
    if ((unsigned long)__Arena1Lo >= 0x81000000) {
        plat_fatal("program data extends past 0x81000000 (%p)", __Arena1Lo);
    }
    n64rt_prepare_memory();

    /* The game looks for controllers once, as soon as it starts, and shows
       "No Controller" forever if there is none. GameCube pads report within a
       frame or two; a Wii Remote only once the player has pressed a button on
       it. So wait here until something is connected. */
    {
        int tries;
        for (tries = 0;; tries++) {
            VIDEO_WaitVSync();
            scan_pads();
#ifdef N64RT_SCREENSHOTS
            int i;
            for (i = 0; i < 4; i++)
                if (testPortsUsed & (1 << i)) padState[i].connected = 1;
                else if (testOnWii) padState[i].connected = 0; /* as test_apply_input */
#endif
            if (padState[0].connected || padState[1].connected || padState[2].connected ||
                padState[3].connected) {
                publish_pads();
                break;
            }
            if (tries == 60) {
                printf("\nConnect a controller: press a button on a Wii Remote\n"
                       "or plug in a GameCube controller.\n");
            }
        }
    }

    apply_video_mode();

    /* From here the screen belongs to GX; log lines only reach the debug port. */
    consoleOn = 0;
    screenLog = 0;
    plat_gfx_init();

    audio_init();

    /* The game busy-waits for the retrace callback, exactly as on N64, so it
       runs below this thread and gets preempted at each vertical retrace. */
    LWP_SetThreadPriority(LWP_GetSelf(), 100);
    if (LWP_CreateThread(&thread, game_thread, NULL, NULL, 256 * 1024, 50) < 0) {
        plat_fatal("could not create game thread");
    }

#ifdef N64RT_SCREENSHOTS
    if (testFfEnd > 0) ff_start();
    mainKThread = KThreadGetSelf();
    mainStarted = 1;
#endif
    for (;;) {
        int busy = !fullSpeed && phase;
        phase ^= 1;
#ifdef N64RT_SCREENSHOTS
        MAIN_STEP("waiting for the retrace");
        if (n64rt_fast_forward)
            ff_wait();
        else
#endif
            VIDEO_WaitVSync();
#ifdef N64RT_SCREENSHOTS
        MAIN_STEP("the retrace's graphics");
#endif
        plat_gfx_retrace();
        apply_vi_black();
        /* The game works out "just pressed" afresh at every retrace, and a
           step only sees the presses from the retrace that started it. So the
           controllers are sampled on those retraces only; otherwise a button
           first seen on an in-between retrace would be missed. That is Harvest
           Moon 64's (NuSystem) way: a libultra game reads the controllers
           itself when it wants them, and one with 60 steps a second then got
           each change up to a step late. N64RT_PADS_EVERY_RETRACE samples
           them at every retrace. */
#ifdef N64RT_PADS_EVERY_RETRACE
        {
#else
        if (!busy) {
#endif
            scan_pads();
#ifdef N64RT_SCREENSHOTS
            test_apply_input();
#endif
            publish_pads();
        }
#ifdef N64RT_SCREENSHOTS
        MAIN_STEP("the game's retrace (n64rt_retrace)");
#endif
        n64rt_retrace(busy);
#ifdef N64RT_PROFILE
        if (totalRetraces % N64RT_PROFILE_EVERY == 0) profile_report();
#endif
#ifdef N64RT_SCREENSHOTS
        if (!COUNT_AT_POLL) test_count_step();
        test_count_stall();
        if (n64rt_fast_forward && testFrame >= testFfEnd) ff_stop();
        mainBeat++;
        if (testOnWii) clock_hold();
        MAIN_STEP("sending the log");
        if (totalRetraces % 60 == 0) net_flush_now();
        if (testDebugWedge && testFrame >= testDebugWedge) {
            testDebugWedge = 0;
            netWedgeNow = 1;
        }
        if (testDebugFatal && testFrame >= testDebugFatal) plat_fatal("debugfatal (script) at frame %u", testFrame);
        if (testDebugHang && testFrame >= testDebugHang) {
            MAIN_STEP("debughang (script)");
            if (sdLogLock != LWP_MUTEX_NULL) LWP_MutexLock(sdLogLock);
            for (;;) usleep(1000 * 1000);
        }
        MAIN_STEP("a screenshot");
        {
            extern void plat_gfx_take_shot(void);
            plat_gfx_take_shot();
        }
        MAIN_STEP("after the screenshot");
        if (testOnWii) clock_release();
        /* A test on the Wii that stops counting frames for two minutes (a
           hang) goes back to the Homebrew Channel (or to the launcher, its
           batch), so the next test can go without someone resetting the
           Wii. */
        if (testOnWii) {
            static unsigned int lastFrame, still;
            if (testFrame != lastFrame) {
                lastFrame = testFrame;
                still = 0;
            } else if (++still == 120 * 60) {
                plat_log("n64rt test: no progress for two minutes, back to the loader");
                quitRequest = QUIT_TO_LOADER;
            }
        }
#endif
        stall_watchdog();
        apply_motors(0);
#ifdef N64RT_SCREENSHOTS
        MAIN_STEP("saving");
#endif
        if (saveDirty && totalRetraces - saveLastRetrace >= SAVE_FLUSH_RETRACES) save_flush();
        if (menuRequest) {
#ifdef N64RT_SCREENSHOTS
            MAIN_STEP("the settings menu");
#endif
            run_menu();
            stallRetraces = 0;
        }

        if (quitRequest != QUIT_NONE) {
            /* Write any save data still waiting, silence the audio, blank the
               screen and go. */
            save_flush();
#ifdef N64RT_SCREENSHOTS
            sdlog_close();
#endif
            apply_motors(1);
            AUDIO_StopDMA();
            AUDIO_RegisterDMACallback(NULL);
            VIDEO_SetBlack(true);
            VIDEO_Flush();
            VIDEO_WaitVSync();
            if (quitRequest == QUIT_TO_LOADER && fromLauncher) {
                /* Started from the n64toWii launcher: go back to it. */
                GX_AbortFrame();
                dolboot_run(DOLBOOT_LAUNCHER_PATH, NULL);
            }
            WPAD_Shutdown();
            if (quitRequest == QUIT_POWER_OFF) SYS_ResetSystem(SYS_POWEROFF, 0, 0);
            exit(0);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Square roots                                                         */
/* ------------------------------------------------------------------ */

/* The Wii's processor has no square root instruction, only an estimate of
   1 / sqrt(x) (the N64's has one, and its games use it freely); the C
   library works a root out bit by bit, about 150 cycles. Two of Newton's
   steps from the estimate, in double precision, give the correctly rounded
   result for every float (all 2^24 significands of both exponent parities
   tried, 2026-12-26). Weak: a game may bring its own. */
extern float __ieee754_sqrtf(float);
__attribute__((weak)) float sqrtf(float x) {
    double d = x, y;
    if (!(x > 0.0f && x <= 3.4028234e38f)) return __ieee754_sqrtf(x);
    __asm__("frsqrte %0,%1" : "=f"(y) : "f"(d));
    y = y * (1.5 - (0.5 * d) * y * y);
    y = y * (1.5 - (0.5 * d) * y * y);
    return (float)(d * y);
}
