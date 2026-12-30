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
/* Which build this is (wii/version.txt, through runtime.mk): in the settings
   menu and in reports. */
#ifndef N64RT_VERSION
#define N64RT_VERSION "unknown"
#endif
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
GXRModeObj *wii_rmode_full; /* the console's own mode, for the size of the display buffers */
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
static volatile int fatalShown; /* the fatal error screen is up: no lock-up report */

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
static int testOnWii;           /* (with the script's settings, below) */
/* The hang alarm asks the lock-up watch to take a test of the launcher's
   batch back to it (1; 2 once taken). */
static volatile int toLauncher;
static unsigned int netSentKB, netSentRest;
static int in_lockup_report(void);
static void lockup_capture(const char *line);
static void lockup_watch_start(void);
/* The log's connection is meant to be up: while it is not, its lines are kept
   (netRing) and it is tried again every 5 s and at the test's end: with the
   wired USB adapter, IOS's whole network now and then resets itself (-104,
   then -126 for every new socket, -114) and is back about 20 s later. The log
   used to give up after 2 s, and the PC took the test for hung (Harvest Moon
   64, 2026-12-30; the game played on). What went wrong is noted, for the log
   once there is a connection, or for the next test's log by way of a file on
   the card. */
static int netWanted;
static s32 netSockCopy; /* netSock + 1: has something else written over it? */
static unsigned long long netRetryAt;
static char netNotes[3 * 1024];
static int netNotesLen, netNotesSaid;
static char netNoteLast[120];
static unsigned int netNoteSame;
#define NET_NOTES_FILE "sd:/n64wii/net-notes.txt"
static unsigned int totalRetraces;
static void net_note(const char *fmt, ...) {
    va_list ap;
    char what[sizeof(netNoteLast)];
    int left = (int)sizeof(netNotes) - netNotesLen;
    va_start(ap, fmt);
    vsnprintf(what, sizeof(what), fmt, ap);
    va_end(ap);
    if (strcmp(what, netNoteLast) == 0) {
        netNoteSame++;
        return;
    }
    if (left < 240) return; /* full */
    if (netNoteSame) netNotesLen += snprintf(netNotes + netNotesLen, left, "n64rt net note: (%u times more)\n", netNoteSame);
    netNoteSame = 0;
    strcpy(netNoteLast, what);
    netNotesLen += snprintf(netNotes + netNotesLen, sizeof(netNotes) - netNotesLen, "n64rt net note: retrace %u: %s\n",
                            totalRetraces, what);
}
/* A new connection to the PC (netSpec, "a.b.c.d:port") that starts with
   the line hello. The socket, or -1. */
static s32 net_dial(const char *hello) {
    struct sockaddr_in sa;
    char ip[32];
    char *colon = strrchr(netSpec, ':');
    s32 sock, r;
    if (colon == NULL || colon - netSpec >= (int)sizeof(ip)) return -1;
    memcpy(ip, netSpec, colon - netSpec);
    ip[colon - netSpec] = 0;
    sock = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sock < 0) {
        net_note("no new socket (%d)", (int)sock);
        return -1;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(atoi(colon + 1));
    sa.sin_addr.s_addr = inet_addr(ip);
    r = net_connect(sock, (struct sockaddr *)&sa, sizeof(sa));
    if (r < 0 || (r = net_send(sock, hello, strlen(hello), 0)) != (s32)strlen(hello)) {
        net_note("socket %d: no connection to %s (%d)", (int)sock, netSpec, (int)r);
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
/* What the PC says it has of the log: a line with the number of bytes, as
   they come in. A stuck connection still has room for a short text log for
   minutes, so nothing above would notice it. No news of bytes sent for 8 s:
   a new connection. */
#define NET_UNCONFIRMED (8ULL * 60750000ULL)
static unsigned int netAcked, netAckLine;
static int netAckSeen;
static unsigned long long netAckTime;
static int netMuted; /* debug ("debugmute"): sends go nowhere, as on such a connection */
static void net_drop_locked(void) {
    if (netSock >= 0 && !netClosedByWatch) net_close(netSock);
    netClosedByWatch = 0;
    netSock = -1;
    netSockCopy = 0;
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
    unsigned long long since = gettime();
    if (n > 1024) n = 1024;
    netSendSince = since;
    if (netWedgeNow) {
        usleep(2100 * 1000); /* debugwedge: as a stuck connection */
        netWedgeNow = 0;
        r = -1;
    } else if (netMuted) {
        r = n;
    } else if (!net_ready(netSock, NET_POLLOUT)) {
        r = -1;
    } else {
        r = net_send(netSock, data, n, 0);
    }
    netSendSince = 0;
    if (r <= 0) net_note("socket %d: a send of %d bytes: %d after %u ms", (int)netSock, n, (int)r,
                         (unsigned)ticks_to_millisecs(gettime() - since));
    return r;
}
static int net_resume_locked(void) {
    int tries;
    netMuted = 0;
    for (tries = 0; tries < 5; tries++) {
        char hello[64], reply[24];
        int len = 0;
        unsigned int got;
        s32 r = 0;
        net_drop_locked();
        if (tries) usleep(300 * 1000);
        snprintf(hello, sizeof(hello), "N64RT-NET RESUME %s\n", N64RT_GAME);
        netSock = net_dial(hello);
        netSockCopy = netSock + 1;
        if (netSock < 0) continue;
        /* The PC's answer: how many bytes of the log it has. */
        while (len < (int)sizeof(reply) - 1) {
            r = net_ready(netSock, NET_POLLIN) ? net_recv(netSock, reply + len, 1, 0) : -1;
            if (r != 1 || reply[len] == '\n') break;
            len++;
        }
        if (r != 1) {
            net_note("socket %d: no answer to the resume (%d)", (int)netSock, (int)r);
            continue;
        }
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
        netAckLine = 0;
        netAckTime = gettime();
        netResumes++;
        net_note("socket %d: connected again, %u bytes of the log in all", (int)netSock, netTotal);
        return 1;
    }
    net_drop_locked();
    netRetryAt = gettime() + 5ULL * 60750000ULL;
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
    if (netWanted) { /* no connection: kept for the next one */
        for (; off < netLen; off++) netRing[netTotal++ % NET_RING] = netBuf[off];
    }
    netLen = 0;
}
/* Reads what the PC has confirmed so far. */
static void net_acks_locked(void) {
    char buf[64];
    int i, polls;
    for (polls = 0; polls < 64 && netSock >= 0; polls++) {
        struct pollsd p;
        s32 r;
        p.socket = netSock;
        p.events = NET_POLLIN;
        p.revents = 0;
        if (net_poll(&p, 1, 0) <= 0 || !(p.revents & NET_POLLIN)) break;
        r = net_recv(netSock, buf, sizeof(buf), 0);
        if (r <= 0) break;
        for (i = 0; i < r; i++) {
            if (buf[i] >= '0' && buf[i] <= '9') {
                netAckLine = netAckLine * 10 + (buf[i] - '0');
            } else if (buf[i] == '\n') {
                if (netAckLine != netAcked) netAckTime = gettime();
                netAcked = netAckLine;
                netAckLine = 0;
                netAckSeen = 1;
            }
        }
    }
    if (netAcked >= netTotal) netAckTime = gettime();
}
static void net_put_locked(const char *line) {
    int n = strlen(line);
    if (netSock < 0 && !netWanted) return;
    if (netLen + n + 1 > (int)sizeof(netBuf)) net_flush_locked();
    if (n + 1 > (int)sizeof(netBuf)) return;
    memcpy(netBuf + netLen, line, n);
    netLen += n;
    netBuf[netLen++] = '\n';
}
void plat_test_sdlog(const char *line, int flush) {
    if (sdLog == NULL && netSock < 0 && !netWanted) return;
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
/* The notes that are not in the log yet, once there is a connection. */
static void net_notes_locked(void) {
    while (netNotesSaid < netNotesLen) {
        char line[200];
        int n = strcspn(netNotes + netNotesSaid, "\n");
        snprintf(line, sizeof(line), "%.*s", n, netNotes + netNotesSaid);
        net_put_locked(line);
        netNotesSaid += n + 1;
    }
}
static void sdlog_close(void) {
    if (sdLogLock == LWP_MUTEX_NULL) return;
    LWP_MutexLock(sdLogLock);
    if (sdLog != NULL) fclose(sdLog);
    sdLog = NULL;
    if (netWanted && netSock < 0) {
        /* The network from the start, as the Homebrew Channel does next. */
        int tries;
        s32 r = -1;
        net_note("the test's end: no connection; the network from the start");
        net_deinit();
        for (tries = 0; tries < 20 && r < 0; tries++) {
            r = net_init();
            if (r < 0) usleep(500 * 1000);
        }
        net_note("network up: %d after %d tries", (int)r, tries);
        if (r >= 0) net_resume_locked();
    }
    net_notes_locked();
    net_put_locked("N64RT-NET END");
    net_flush_locked();
    if (netAckSeen) {
        /* Until the PC has it all, on a new connection if need be. */
        int again;
        for (again = 0; again < 2; again++) {
            unsigned long long start = gettime();
            while (net_acks_locked(), netSock >= 0 && netAcked < netTotal && gettime() - start < NET_STUCK) usleep(20 * 1000);
            if (netSock < 0 || netAcked >= netTotal || !net_resume_locked()) break;
        }
    }
    if (netWanted && (netSock < 0 || (netAckSeen && netAcked < netTotal))) {
        FILE *f = fopen(NET_NOTES_FILE, "a");
        if (f != NULL) {
            fprintf(f, "%s: the PC has %u of %u bytes of the log\n%s", N64RT_GAME, netAcked, netTotal, netNotes);
            fclose(f);
        }
    }
    netWanted = 0;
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
    snprintf(hello, sizeof(hello), "N64RT-NET 2 %s\n", N64RT_GAME);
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
            netWanted = 1;
            netSockCopy = netSock + 1;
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

/* The error screen: the text console over whatever the game was showing, and
   no sound (the last bit of it would go on and on). */
static volatile int audioPaused;
static void fatal_open(void) {
    int i;
    if (!consoleOn && wii_xfb[0] != NULL) {
        /* The screen belongs to GX by now: put the text console back. */
        VIDEO_ClearFrameBuffer(wii_rmode, wii_xfb[0], COLOR_BLACK);
        console_init(wii_xfb[0], 16, 16, wii_rmode->fbWidth - 32, wii_rmode->xfbHeight - 32,
                     wii_rmode->fbWidth * VI_DISPLAY_PIX_SZ);
        VIDEO_SetNextFramebuffer(wii_xfb[0]);
        VIDEO_SetBlack(false);
        VIDEO_Flush();
    }
    plat_menu_showing = 1; /* the game's pictures stay off the screen */
    consoleOn = 1;
    screenLog = 1;
    audioPaused = 1;
    for (i = 0; i < 4; i++) { /* no motor left running */
        PAD_ControlMotor(i, PAD_MOTOR_STOP_HARD);
        WPAD_Rumble(i, 0);
    }
}

/* Waits for a button and goes back to where the game was started from. */
static void fatal_wait(void) {
    int frames = 0, i;
    OSReport("\nPress any button to go back to the %s.\n", fromLauncher ? "launcher" : "loader");
    for (;;) {
        VIDEO_WaitVSync();
        /* After a second (so the button that launched us doesn't count). */
        if (++frames > 60) {
            PAD_ScanPads();
            WPAD_ScanPads();
            for (i = 0; i < 4; i++) {
                if (!PAD_ButtonsDown(i) && !WPAD_ButtonsDown(i)) continue;
                if (fromLauncher) {
                    GX_AbortFrame();
                    dolboot_run(DOLBOOT_LAUNCHER_PATH, NULL);
                }
                exit(0);
            }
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

void plat_fatal(const char *fmt, ...) {
    static char buf[2048];
    va_list ap;
    fatal_open();
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OSReport("FATAL: %s\n", buf);
    {
        char line[300];
        snprintf(line, sizeof(line), "FATAL: %.280s", buf);
        plat_test_sdlog(line, 1);
#ifdef N64RT_SCREENSHOTS
        fatalShown = 1;
#endif
    }
    fatal_wait();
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
static int testMenuScript; /* test builds: play a sequence in the menu: 1 the fixed one, else testMenuKeys[this - 2] */
static char testMenuKeys[16][32];
static unsigned int testMenuSecs[16]; /* how long to repeat the keys after a '*' */
static int testMenuUsed, testMenuFrames;
/* The scripted keys: one every 20 frames, held for 4; "back" once they are
   all pressed. One count for the menu and its controls page. */
static int test_menu_keys(void) {
    const char *keys = testMenuKeys[testMenuScript - 2], *star = strchr(keys, '*');
    int at = testMenuFrames++ - 20;
    if (at < 0 || at % 20 >= 4) return 0;
    if (star != NULL && star[1] && at / 20 >= star - keys) {
        if (at / 60 >= (int)testMenuSecs[testMenuScript - 2]) return 8;
        at = 20 * (star + 1 - keys + (at / 20 - (star - keys)) % (int)strlen(star + 1));
    }
    at /= 20;
    if (at >= (int)strlen(keys)) return 8;
    switch (keys[at]) {
        case 'u': return 1;
        case 'd': return 2;
        case 'a': return 4;
        case 'b': return 8;
        case 'l': return 16;
        case 'r': return 32;
    }
    return 0;
}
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
       menu  <frame> [keys]                 open the settings menu and run a
                                            fixed sequence in it, or press
                                            these: u d l r a b, - for none
                                            (then back until it is closed).
                                            It opens on "Video output"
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
       sendfile <path>                      put the last 24 KB of a text file
                                            on the card into the log (over the
                                            network: a player's crash report,
                                            sd:/n64wii/<game>/n64rt-log.txt)
       debughang <frame>                    the main loop stops for good at
                                            that frame, holding the log's
                                            lock (to try the lock-up report)
       stamp                                every picture's number in its top
                                            lines, and with fps=60 only the
                                            in-between ones on the TV, for a
                                            recording (tools/framedump.py)
       hands <frame>                        from here on the real controllers
                                            play, not the script
       debugmute <frame>                    sends to the PC go nowhere from
                                            here, until it connects again
       debugwedge <frame>                   the next send to the PC hangs
                                            until cut off (to try the resume)
       debugfatal <frame>                   the fatal error screen at that
                                            frame (a batch test goes back to
                                            the launcher after 10 s)
       debugcrash <frame>                   the game's thread stores to
                                            memory that is not there (a trap
                                            where that does nothing: Dolphin
                                            without N64RT_STRICT=1)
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
static unsigned int testDebugCrash;       /* script line "debugcrash" */
static unsigned int testDebugWedge;       /* script line "debugwedge" */
static unsigned int testDebugMute;        /* script line "debugmute" */
static unsigned int testHands;            /* script line "hands": from this frame on the real controllers count */
static char testSendFile[4][96];          /* script lines "sendfile" */
static int testSendFiles;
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
        if (strncmp(line, "stamp", 5) == 0) {
            extern int plat_test_stamp;
            extern unsigned int (*n64rt_log_cuts)(void);
            extern unsigned int plat_test_frame(void);
            plat_test_stamp = 1;
            n64rt_log_cuts = plat_test_frame;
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
        if (sscanf(line, "debugcrash %u", &testDebugCrash) == 1) continue;
        /* Debug: at this frame the next send to the PC hangs until the
           lock-up thread cuts it off, to try the resume. */
        if (sscanf(line, "debugwedge %u", &testDebugWedge) == 1) continue;
        if (sscanf(line, "debugmute %u", &testDebugMute) == 1) continue;
        if (sscanf(line, "hands %u", &testHands) == 1) continue;
        if (testSendFiles < 4 && sscanf(line, "sendfile %95s", testSendFile[testSendFiles]) == 1) {
            testSendFiles++;
            continue;
        }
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
            e->value = 0;
            if (testMenuUsed < 16 && sscanf(line, "menu %*u %31s %u", testMenuKeys[testMenuUsed], &testMenuSecs[testMenuUsed]) >= 1)
                e->value = ++testMenuUsed;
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
    if (testHands && testFrame >= testHands) return;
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
            testMenuScript = e->value ? (int)e->value + 1 : 1;
            testMenuFrames = 0;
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

/* Controls: what each button of a Wii controller presses on the N64 one. The
   standard layout is below; a game can have its own (N64RT_OPT_C_PLAY), and
   the player can change any button in the settings menu ("Controls") or in
   settings.txt, e.g. gc.l=Z or classic.x=C-right (more than one: A+C-down).
   HOME, or L + R + Z on a GameCube pad, opens the settings menu, whatever
   those buttons are set to. */
enum { PAD_GC, PAD_CLASSIC, PAD_NUNCHUK, PAD_REMOTE, PAD_TYPES };
#define PAD_INPUTS 20
typedef struct {
    const char *key, *name; /* in settings.txt, in the menu */
    u32 held;               /* the Wii library's button bit; 0: a direction of the second stick */
    unsigned short n64;     /* standard layout */
    unsigned short cplay;   /* N64RT_OPT_C_PLAY; 0: as the standard one */
} PadInput;
static const char *const padKeys[PAD_TYPES] = { "gc", "classic", "nunchuk", "remote" };
static const char *const padNames[PAD_TYPES] = { "GameCube controller", "Classic Controller", "Wii Remote + Nunchuk",
                                                 "Wii Remote on its side (the d-pad is the stick)" };
/* The second stick's four come last, in this order: up, down, left, right. */
static const PadInput padInputs[PAD_TYPES][PAD_INPUTS] = {
    { { "a", "A", PAD_BUTTON_A, N64_A, N64_A | N64_CD },
      { "b", "B", PAD_BUTTON_B, N64_B, N64_B | N64_CL },
      { "x", "X", PAD_BUTTON_X, N64_CR },
      { "y", "Y", PAD_BUTTON_Y, N64_CL, N64_CU },
      { "l", "L", PAD_TRIGGER_L, N64_Z, N64_L },
      { "r", "R", PAD_TRIGGER_R, N64_R },
      { "z", "Z", PAD_TRIGGER_Z, N64_L, N64_Z },
      { "start", "Start", PAD_BUTTON_START, N64_START },
      { "up", "D-pad up", PAD_BUTTON_UP, N64_DU },
      { "down", "D-pad down", PAD_BUTTON_DOWN, N64_DD },
      { "left", "D-pad left", PAD_BUTTON_LEFT, N64_DL },
      { "right", "D-pad right", PAD_BUTTON_RIGHT, N64_DR },
      { "c-up", "C-stick up", 0, N64_CU },
      { "c-down", "C-stick down", 0, N64_CD },
      { "c-left", "C-stick left", 0, N64_CL },
      { "c-right", "C-stick right", 0, N64_CR } },
    { { "a", "a", WPAD_CLASSIC_BUTTON_A, N64_A, N64_A | N64_CD },
      { "b", "b", WPAD_CLASSIC_BUTTON_B, N64_B, N64_B | N64_CL },
      { "x", "x", WPAD_CLASSIC_BUTTON_X, N64_CR },
      { "y", "y", WPAD_CLASSIC_BUTTON_Y, N64_CL, N64_CU },
      { "l", "L", WPAD_CLASSIC_BUTTON_FULL_L, N64_L },
      { "r", "R", WPAD_CLASSIC_BUTTON_FULL_R, N64_R },
      { "zl", "ZL", WPAD_CLASSIC_BUTTON_ZL, N64_Z },
      { "zr", "ZR", WPAD_CLASSIC_BUTTON_ZR, N64_Z },
      { "plus", "+", WPAD_CLASSIC_BUTTON_PLUS, N64_START },
      { "minus", "-", WPAD_CLASSIC_BUTTON_MINUS, 0 },
      { "up", "D-pad up", WPAD_CLASSIC_BUTTON_UP, N64_DU },
      { "down", "D-pad down", WPAD_CLASSIC_BUTTON_DOWN, N64_DD },
      { "left", "D-pad left", WPAD_CLASSIC_BUTTON_LEFT, N64_DL },
      { "right", "D-pad right", WPAD_CLASSIC_BUTTON_RIGHT, N64_DR },
      { "c-up", "Right stick up", 0, N64_CU },
      { "c-down", "Right stick down", 0, N64_CD },
      { "c-left", "Right stick left", 0, N64_CL },
      { "c-right", "Right stick right", 0, N64_CR } },
    { { "a", "A", WPAD_BUTTON_A, N64_A, N64_A | N64_CD },
      { "b", "B", WPAD_BUTTON_B, N64_B, N64_B | N64_CU },
      { "z", "Z (Nunchuk)", WPAD_NUNCHUK_BUTTON_Z, N64_Z, N64_CR },
      { "c", "C (Nunchuk)", WPAD_NUNCHUK_BUTTON_C, N64_CD, N64_CL },
      { "plus", "+", WPAD_BUTTON_PLUS, N64_START },
      { "minus", "-", WPAD_BUTTON_MINUS, 0 },
      { "1", "1", WPAD_BUTTON_1, N64_L },
      { "2", "2", WPAD_BUTTON_2, N64_R },
      { "up", "D-pad up", WPAD_BUTTON_UP, N64_CU, N64_DU },
      { "down", "D-pad down", WPAD_BUTTON_DOWN, N64_CD, N64_DD },
      { "left", "D-pad left", WPAD_BUTTON_LEFT, N64_CL, N64_DL },
      { "right", "D-pad right", WPAD_BUTTON_RIGHT, N64_CR, N64_DR } },
    { { "2", "2", WPAD_BUTTON_2, N64_A },
      { "1", "1", WPAD_BUTTON_1, N64_B },
      { "a", "A", WPAD_BUTTON_A, N64_Z },
      { "b", "B", WPAD_BUTTON_B, N64_CD },
      { "plus", "+", WPAD_BUTTON_PLUS, N64_START },
      { "minus", "-", WPAD_BUTTON_MINUS, N64_CU } },
};
static unsigned short padMap[PAD_TYPES][PAD_INPUTS]; /* what each presses now */
static int padLastType; /* the kind of controller last touched: the one the menu's page is for */

/* This game's own layout, before the player's changes. */
static unsigned short pad_default(int type, int i) {
    const PadInput *in = &padInputs[type][i];
    if ((game_options() & N64RT_OPT_C_PLAY) && in->cplay) return in->cplay;
    /* (with a Nunchuk the Remote's d-pad is the C buttons, unless the game is
       played on the d-pad) */
    if ((game_options() & N64RT_OPT_DPAD_ONLY) && type == PAD_NUNCHUK &&
        (in->held & (WPAD_BUTTON_UP | WPAD_BUTTON_DOWN | WPAD_BUTTON_LEFT | WPAD_BUTTON_RIGHT)))
        return in->cplay;
    return in->n64;
}
static void pad_defaults(int type) {
    int i;
    for (i = 0; i < PAD_INPUTS && padInputs[type][i].key; i++) padMap[type][i] = pad_default(type, i);
}

/* The N64 buttons for what is held on a controller of this kind; cx and cy:
   its second stick, -1, 0 or 1 each. In the settings menu always the standard
   layout, so that a layout that lacks a button cannot lock the player out. */
static unsigned short pad_buttons(int type, u32 held, int cx, int cy) {
    unsigned short b = 0;
    int i, second = 0;
    for (i = 0; i < PAD_INPUTS && padInputs[type][i].key; i++) {
        const PadInput *in = &padInputs[type][i];
        int on = in->held ? (held & in->held) != 0
                 : second == 0 ? cy > 0 : second == 1 ? cy < 0 : second == 2 ? cx < 0 : cx > 0;
        if (!in->held) second++;
        if (on) b |= plat_menu_showing ? in->n64 : padMap[type][i];
        if (on) padLastType = type;
    }
    return b;
}

static void scan_wiimote(int chan) {
    u32 type, held;
    unsigned short b;
    int x = 0, y = 0, cx = 0, cy = 0;
    struct expansion_t exp;

    if (WPAD_Probe(chan, &type) != WPAD_ERR_NONE) return;
    held = WPAD_ButtonsHeld(chan);
    if (held & (WPAD_BUTTON_HOME | (type == WPAD_EXP_CLASSIC ? WPAD_CLASSIC_BUTTON_HOME : 0))) menuRequest = 1;

    if (type == WPAD_EXP_CLASSIC) {
        WPAD_Expansion(chan, &exp);
        stick_xy(&exp.classic.ljs, &x, &y);
        stick_xy(&exp.classic.rjs, &cx, &cy);
        b = pad_buttons(PAD_CLASSIC, held, cx > 40 ? 1 : cx < -40 ? -1 : 0, cy > 40 ? 1 : cy < -40 ? -1 : 0);
    } else if (type == WPAD_EXP_NUNCHUK) {
        WPAD_Expansion(chan, &exp);
        stick_xy(&exp.nunchuk.js, &x, &y);
        b = pad_buttons(PAD_NUNCHUK, held, 0, 0);
    } else {
        /* Held sideways: the d-pad's "right" points up. */
        if (held & WPAD_BUTTON_RIGHT) y = 80;
        if (held & WPAD_BUTTON_LEFT) y = -80;
        if (held & WPAD_BUTTON_UP) x = -80;
        if (held & WPAD_BUTTON_DOWN) x = 80;
        b = pad_buttons(PAD_REMOTE, held, 0, 0);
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
        u32 held;
        unsigned short b;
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
        /* A trigger counts from half way: its click at the end is stiff. */
        if (PAD_TriggerL(i) > 100) held |= PAD_TRIGGER_L;
        if (PAD_TriggerR(i) > 100) held |= PAD_TRIGGER_R;
        cx = PAD_SubStickX(i);
        cy = PAD_SubStickY(i);
        b = pad_buttons(PAD_GC, held, cx > 50 ? 1 : cx < -50 ? -1 : 0, cy > 50 ? 1 : cy < -50 ? -1 : 0);

        padState[i].buttons = b;
        padState[i].stick_x = (signed char)clamp80(PAD_StickX(i));
        padState[i].stick_y = (signed char)clamp80(PAD_StickY(i));
    }

    /* Wii Remotes: remote N feeds the same N64 port as GameCube pad N. */
    WPAD_ScanPads();
    for (i = 0; i < 4; i++) scan_wiimote(i);

}

void plat_read_pads(PlatPad pads[4]) {
#ifdef N64RT_SCREENSHOTS
    if (testDebugCrash && testFrame >= testDebugCrash) {
        testDebugCrash = 0;
        *(volatile u32 *)0x10 = 1;
        __asm__ volatile("trap");
    }
#endif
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
            extern unsigned int n64rt_audio_gaps(unsigned int *samples, unsigned int *wait, unsigned int *dropped)
                __attribute__((weak));
            unsigned int dry = 0, wait = 0, dropped = 0, gaps = n64rt_audio_gaps ? n64rt_audio_gaps(&dry, &wait, &dropped) : 0;
            if (gaps != 0 && peak > 0)
                plat_log("n64rt audio: %u gaps in the last 250 blocks, %u of %u samples", gaps, dry, 250u * AUDIO_FRAMES);
            if (peak > 0) plat_log("n64rt audio: heard after %u ms, %u buffers dropped", wait, dropped);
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
       fps=original     as on the N64 (default)
       gc.l=Z           what a button presses (gc, classic, nunchuk, remote;
                        the buttons' names: padInputs, n64Buttons). Only the
                        ones the player changed are saved. */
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
    int t;
    for (t = 0; t < PAD_TYPES; t++) pad_defaults(t);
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

/* The N64's buttons by name, in the order the menu steps through them. */
static const struct {
    const char *name;
    unsigned short bit;
} n64Buttons[] = { { "none", 0 },        { "A", N64_A },           { "B", N64_B },
                   { "Z", N64_Z },       { "L", N64_L },           { "R", N64_R },
                   { "Start", N64_START }, { "C-up", N64_CU },     { "C-down", N64_CD },
                   { "C-left", N64_CL }, { "C-right", N64_CR },    { "D-pad-up", N64_DU },
                   { "D-pad-down", N64_DD }, { "D-pad-left", N64_DL }, { "D-pad-right", N64_DR } };
#define N64_BUTTONS (int)(sizeof(n64Buttons) / sizeof(n64Buttons[0]))
static const char *n64_names(unsigned short bits, char *out, size_t size) {
    int i;
    out[0] = 0;
    if (bits == 0) return n64Buttons[0].name;
    for (i = 1; i < N64_BUTTONS; i++) {
        size_t n = strlen(out);
        if (bits & n64Buttons[i].bit) snprintf(out + n, size - n, "%s%s", n ? "+" : "", n64Buttons[i].name);
    }
    return out;
}

/* A line of the controls, "<controller>.<button>=<N64 button>[+...]"; 0 if it
   is not one, or not a known one. */
static int apply_control(const char *line) {
    const char *dot = strchr(line, '.'), *eq = strchr(line, '=');
    int t, i, k;
    if (dot == NULL || eq == NULL || dot > eq) return 0;
    for (t = 0; t < PAD_TYPES; t++)
        if (strlen(padKeys[t]) == (size_t)(dot - line) && strncmp(line, padKeys[t], dot - line) == 0) break;
    if (t == PAD_TYPES) return 0;
    for (i = 0; i < PAD_INPUTS && padInputs[t][i].key; i++) {
        unsigned short bits = 0;
        const char *p = eq + 1;
        if (strlen(padInputs[t][i].key) != (size_t)(eq - dot - 1) || strncmp(dot + 1, padInputs[t][i].key, eq - dot - 1) != 0)
            continue;
        for (;;) {
            size_t n = strcspn(p, "+");
            for (k = 0; k < N64_BUTTONS; k++)
                if (strlen(n64Buttons[k].name) == n && strncasecmp(p, n64Buttons[k].name, n) == 0) break;
            if (k == N64_BUTTONS) return 0;
            bits |= n64Buttons[k].bit;
            if (p[n] == 0) break;
            p += n + 1;
        }
        padMap[t][i] = bits;
        return 1;
    }
    return 0;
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
#ifdef N64RT_SCREENSHOTS
            else if (strcmp(line, "controls=log") == 0) {
                /* tests: what every button of every controller presses */
                char names[80];
                int t, i;
                for (t = 0; t < PAD_TYPES; t++)
                    for (i = 0; i < PAD_INPUTS && padInputs[t][i].key; i++)
                        plat_log("n64rt test: %s.%s=%s", padKeys[t], padInputs[t][i].key,
                                 n64_names(padMap[t][i], names, sizeof(names)));
            }
#endif
            else if (apply_control(line)) {
            }
            else if (line[0] && line[0] != '#') plat_log("n64rt: settings: ignoring \"%s\"", line);
}

static void load_settings(void) {
    char line[96];
    FILE *f;
    int t;

    for (t = 0; t < PAD_TYPES; t++) pad_defaults(t);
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
    {
        char names[80];
        int t, i;
        for (t = 0; t < PAD_TYPES; t++)
            for (i = 0; i < PAD_INPUTS && padInputs[t][i].key; i++)
                if (padMap[t][i] != pad_default(t, i))
                    fprintf(f, "%s.%s=%s\n", padKeys[t], padInputs[t][i].key, n64_names(padMap[t][i], names, sizeof(names)));
    }
    fclose(f);
}

int plat_smooth_240p(void) { return want240p == 1; }

/* Switch between the console's own mode and the single-field ("double
   strike") 240-line mode for this TV system. */
static int apply_video_mode(void) {
    GXRModeObj *m = preferredMode;
    if (want240p) {
        switch (preferredMode->viTVMode >> 2) {
            case VI_PAL: m = &TVPal264Ds; break;
            case VI_MPAL: m = &TVMpal240Ds; break;
            case VI_EURGB60: m = &TVEurgb60Hz240Ds; break;
            default: m = &TVNtsc240Ds; break;
        }
    }
    if (m == wii_rmode) return 0;
    wii_rmode = m;
    VIDEO_SetBlack(true);
    VIDEO_Configure(m);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    VIDEO_WaitVSync();
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    return 1;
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

enum { MENU_VIDEO, MENU_ASPECT, MENU_SPEED, MENU_FPS, MENU_SPLIT, MENU_DRAW, MENU_RUMBLE, MENU_CONTROLS, MENU_RESUME, MENU_EXIT,
       MENU_COUNT };

/* Items this game shows (the speed and the game's own options are optional). */
static int menu_shown(int i) {
    if (i == MENU_SPEED) return n64rt_has_speed_setting;
    if (i == MENU_SPLIT) return (game_options() & N64RT_OPT_SMOOTH_SPLIT) != 0;
    if (i == MENU_DRAW) return (game_options() & N64RT_OPT_FAR_DRAW) != 0;
    if (i == MENU_RUMBLE) return rumbleUsed; /* games that look for a Rumble Pak */
    return 1;
}

/* The menu's text, drawn here and not by the library's console: its letters
   are 16 lines tall, which in a 240-line mode is twice as tall on the TV as in
   the others. There every two lines are drawn as one, grey where only one of
   them is lit, so the menu looks the same in all modes. Also used by the
   freeze report, so nothing here may wait for anything. */
#define MENU_ROWS 28
#define MENU_COLS 76
extern unsigned char console_font_8x16[]; /* libogc's */
static char menuText[MENU_ROWS][MENU_COLS], menuShown[MENU_ROWS][MENU_COLS];
static void text_open(void) { /* an empty screen */
    VIDEO_ClearFrameBuffer(wii_rmode, menuXfb, COLOR_BLACK);
    memset(menuShown, ' ', sizeof(menuShown));
    memset(menuText, ' ', sizeof(menuText));
}
static void text_clear(void) { memset(menuText, ' ', sizeof(menuText)); }
static void text_show(void) { /* the letters that changed */
    int half = wii_rmode->xfbHeight <= 288, stride = wii_rmode->fbWidth / 2, row, col, x, y;
    for (row = 0; row < MENU_ROWS; row++) {
        for (col = 0; col < MENU_COLS; col++) {
            const unsigned char *g = &console_font_8x16[16 * (unsigned char)menuText[row][col]];
            volatile u32 *to = (volatile u32 *)menuXfb + ((16 + 16 * row) >> half) * stride + 8 + 4 * col;
            if (menuShown[row][col] == menuText[row][col]) continue;
            menuShown[row][col] = menuText[row][col];
            for (y = 0; y < 16 >> half; y++, to += stride) {
                unsigned int a = half ? (y ? g[2 * y - 1] : 0) : g[y], b = half ? g[2 * y] : g[y];
                for (x = 0; x < 4; x++) {
                    static const unsigned char luma[3] = { 16, 150, 235 };
                    int l = 7 - 2 * x, k = l - 1;
                    to[x] = (u32)luma[(a >> l & 1) + (b >> l & 1)] << 24 | 0x00800080u |
                            (u32)luma[(a >> k & 1) + (b >> k & 1)] << 8;
                }
            }
        }
    }
}
static void menu_line(int row, const char *fmt, ...) {
    char line[MENU_COLS + 1];
    va_list ap;
    int n;
    if (row < 0 || row >= MENU_ROWS) return;
    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line) - 3, fmt, ap); /* (from the third column) */
    va_end(ap);
    if (n > (int)sizeof(line) - 4) n = sizeof(line) - 4;
    if (n > 0) memcpy(&menuText[row][3], line, n);
}

/* What the main loop is doing and that it still moves: for the lock-up reports
   (the one below, and the tests' own). */
static volatile unsigned int mainBeat, mainStarted;
static const char *volatile mainStep = "starting";
#define MAIN_STEP(name) (mainStep = (name))
static KThread *mainKThread;

/* Tony Hawk stood still on a player's Wii as the settings menu closed, with no
   crash screen, as nothing had crashed (2026-12-30): a photo of the TV said
   nothing. So a thread above all others looks every second whether the main
   loop moves, and after 10 s puts on the TV where it stands. If it goes on
   after all (a slow SD card), the game's picture comes back. */
extern unsigned int plat_gfx_hang_count(void);
static int freezeUp;
static void freeze_report(int seconds) {
    int row = 9, n = 0, k;
    text_open();
    menu_line(2, "The game has stopped.  " N64RT_GAME ", build " N64RT_VERSION);
    menu_line(4, "For %d s at: %s", seconds, mainStep);
    menu_line(5, "retrace %u, video %s, frame rate %s, GPU stops %u%s%s", totalRetraces,
              want240p == 2 ? "240p-sharp" : want240p ? "240p" : "auto", n64rt_opt_interp ? "60" : "original",
              plat_gfx_hang_count(), plat_gpu_waiting ? ", waits for the GPU" : "", plat_gfx_busy ? ", drawing" : "");
    if (mainKThread != NULL) {
        u32 *sp = (u32 *)mainKThread->ctx.gpr[1];
        char where[80];
        menu_line(7, "pc %08x  lr %08x  called from", (unsigned)mainKThread->ctx.pc, (unsigned)mainKThread->ctx.lr);
        for (k = 0; k < 24; k++) {
            u32 *next;
            if ((u32)sp < 0x80000000u || (u32)sp >= 0x81800000u || ((u32)sp & 3)) break;
            next = (u32 *)sp[0];
            if ((u32)next < 0x80000000u || (u32)next >= 0x81800000u || ((u32)next & 3)) break;
            n += snprintf(where + n, sizeof(where) - n, "%08x  ", (unsigned)next[1]);
            if (k % 6 == 5) {
                menu_line(row++, "%s", where);
                n = 0;
            }
            sp = next;
        }
        if (n) menu_line(row++, "%s", where);
    }
    menu_line(row + 1, "Please take a photo of this screen and send it to the project's");
    menu_line(row + 2, "issue page on GitHub, with what you were doing.");
    menu_line(row + 4, "Reset button on the Wii: back to the Wii Menu.");
    text_show();
    VIDEO_SetNextFramebuffer(menuXfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
}
static void *freeze_watch(void *arg) {
    unsigned int last = 0;
    int still = 0, menuWas = 0;
    (void)arg;
    for (;;) {
        usleep(1000 * 1000);
        if (!mainStarted || fatalShown) continue;
#ifdef N64RT_SCREENSHOTS
        /* The tests' own report does this; screenshots take the main loop long. */
        if (!testDebugHang && !(testHands && testFrame >= testHands)) continue;
#endif
        if (mainBeat != last) {
            last = mainBeat;
            still = 0;
            if (freezeUp) {
                extern void *plat_gfx_last_xfb(void);
                freezeUp = 0;
                plat_menu_showing = menuWas;
                if (menuWas) text_open(); /* (its text returns at the next press) */
                else VIDEO_SetNextFramebuffer(plat_gfx_last_xfb());
                VIDEO_Flush();
            }
        } else if (++still == 10) {
            freezeUp = 1;
            menuWas = plat_menu_showing;
            plat_menu_showing = 1; /* the game's pictures stay off the screen */
            audioPaused = 1;
            freeze_report(still);
#ifdef N64RT_SCREENSHOTS
            plat_gfx_dump_xfb((const unsigned char *)menuXfb, 900004);
#endif
        }
        if (freezeUp && quitRequest != QUIT_NONE)
            SYS_ResetSystem(quitRequest == QUIT_POWER_OFF ? SYS_POWEROFF : SYS_RETURNTOMENU, 0, 0);
    }
    return NULL;
}

static void menu_draw(int sel) {
    const char *const aspects[] = { CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? "Auto (side bars: the Wii is set to 16:9)"
                                                                              : "Auto (whole screen: the Wii is set to 4:3)",
                                    "Side bars always (for 16:9 TVs)", "Stretch to fill the screen" };
    const char *values[MENU_COUNT];
    static const char *const labels[MENU_COUNT] = { "Video output", "Picture shape", "Game speed", "Frame rate",
                                                    "Split screen", "Draw distance", "Rumble", "Controls",
                                                    "Back to the game", "Exit to the loader" };
    int i, row = 4;
    values[MENU_VIDEO] = want240p == 2 ? "240p, sharp edges (for CRT TVs)"
                       : want240p ? "240p, smoothed edges (for CRT TVs)"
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
    values[MENU_CONTROLS] = "What each button does";
    values[MENU_RESUME] = values[MENU_EXIT] = "";

    text_clear();
    menu_line(2, "Settings        " N64RT_GAME ", build " N64RT_VERSION);
    for (i = 0; i < MENU_COUNT; i++) {
        if (!menu_shown(i)) continue;
        if (i == MENU_RESUME) row++; /* a gap before the actions */
        menu_line(row++, "%s %-18s %s", i == sel ? ">" : " ", labels[i], values[i]);
    }
    menu_line(row + 1, "Up/Down: choose    A: change    B: back to the game");
    if (sel == MENU_ASPECT) {
        menu_line(row + 3, "Side bars keep the picture 4:3 on a widescreen TV. On a 4:3 TV");
        menu_line(row + 4, "they squeeze it: choose Auto there.");
    } else if (sel == MENU_SPEED) {
        menu_line(row + 3, "Double runs the whole game twice as fast, not just smoother.");
    } else if (sel == MENU_FPS) {
        menu_line(row + 3, "60 adds pictures between the game's own, for smoother motion.");
        menu_line(row + 4, "The game runs at its usual speed; the picture is 1/60 s later.");
    } else if (sel == MENU_SPLIT) {
        menu_line(row + 3, "The N64 drew fewer pictures a second in split screen (15 or 20);");
        menu_line(row + 4, "Smooth draws 30. The game runs at the same speed either way.");
    } else if (sel == MENU_DRAW) {
        menu_line(row + 3, "Far draws scenery and objects further ahead (less pop-in).");
    } else if (sel == MENU_RUMBLE && n64rt_contpak_linked) {
        menu_line(row + 3, "On the N64 a controller held a Rumble Pak or a Controller Pak.");
        menu_line(row + 4, "This game can save to the Controller Pak in controller 1; rumble");
        menu_line(row + 5, "there too takes it out (its saves come back when set back).");
    }
    text_show();
}

/* The controls page: the buttons of one kind of controller, the one last
   used, and what each presses on the N64 one. Two rows more: the game's own
   layout, and back. */
static int control_count(int type) {
    int n = 0;
    while (n < PAD_INPUTS && padInputs[type][n].key) n++;
    return n;
}
static void controls_draw(int type, int sel) {
    int n = control_count(type), list, top, i, first = 4;
    char names[80];
    list = MENU_ROWS - first - 5;
    if (list > n + 2) list = n + 2;
    top = sel - list / 2;
    if (top > n + 2 - list) top = n + 2 - list;
    if (top < 0) top = 0;
    text_clear();
    menu_line(first - 2, "Controls: %s", padNames[type]);
    for (i = top; i < top + list; i++) {
        const char *mark = i == sel ? ">" : " ";
        if (i < n)
            menu_line(first + i - top, "%s %-18s N64 %s%s", mark, padInputs[type][i].name,
                      n64_names(padMap[type][i], names, sizeof(names)), padMap[type][i] != pad_default(type, i) ? "  (changed)" : "");
        else menu_line(first + i - top, "%s %s", mark, i == n ? "Put the original layout back" : "Back");
    }
    menu_line(first + list + 1, "Up/Down: button    Left/Right or A: what it does    B: back");
    menu_line(first + list + 2, "Another kind of controller: press a button on it.");
    text_show();
}

/* The next (or previous) thing a button can press: nothing, one N64 button,
   or, where the game's own layout has two together, those. */
static unsigned short control_step(int type, int i, int dir) {
    unsigned short own = pad_default(type, i), now = padMap[type][i];
    int k, count = N64_BUTTONS, at = 0;
    int pair = own != 0 && (own & (own - 1)) != 0;
    for (k = 0; k < count; k++)
        if (n64Buttons[k].bit == now) at = k;
    if (pair && now == own) at = count;
    if (pair) count++;
    at = (at + dir + count) % count;
    return at == N64_BUTTONS ? own : n64Buttons[at].bit;
}

#ifdef N64RT_SCREENSHOTS
/* The menus hold up the main loop: its log lines on their way while one is
   open. And what is pressed there, for a run played by hand. */
static void net_flush_now(void);
static void menu_alive(const char *where, int sel, int now, int pressed) {
    static unsigned int n;
    if (pressed)
        plat_log("n64rt menu: %s, line %d, keys %02x, pressed %02x, controller kind %d", where, sel, now, pressed, padLastType);
    if (++n % 30 == 0) net_flush_now();
}
#endif

/* Where the menus take a stick to be pushed: -1, 0 or 1 on this axis. It
   counts from 40 and until it is back under 25, so one push is one step; and
   as a stick let go swings past the middle, the other direction does not
   count for a sixth of a second after (the mark was a line off, and A then
   changed another setting than the one meant). */
static int menu_stick(int pad, int axis, int v) {
    static struct { signed char dir, last; unsigned char quiet; } st[4][2], *s;
    int d = v > 40 ? 1 : v < -40 ? -1 : 0;
    s = &st[pad][axis];
    if (s->quiet) s->quiet--;
    if (s->dir && v * s->dir < 25) {
        s->last = s->dir;
        s->dir = 0;
        s->quiet = 10;
    }
    if (!s->dir && d && !(s->quiet && d != s->last)) s->dir = d;
    return s->dir;
}

/* The menu's buttons, from every controller: 1 up, 2 down, 4 A or Start,
   8 B, 16 left, 32 right. Up and down: the stick, the d-pad, or C-up/C-down
   (a Wii Remote's d-pad when a Nunchuk is plugged in). */
static int menu_keys(void) {
    int i, now = 0;
    for (i = 0; i < 4; i++) {
        int x = padState[i].stick_x, y = padState[i].stick_y;
        if (!padState[i].connected) continue;
        /* One direction at a time: the one it is pushed further in. */
        x = menu_stick(i, 0, abs(x) > abs(y) ? x : 0);
        y = menu_stick(i, 1, abs(y) >= abs(padState[i].stick_x) ? y : 0);
        if (y > 0 || (padState[i].buttons & (N64_DU | N64_CU))) now |= 1;
        if (y < 0 || (padState[i].buttons & (N64_DD | N64_CD))) now |= 2;
        if (padState[i].buttons & (N64_A | N64_START)) now |= 4;
        if (padState[i].buttons & N64_B) now |= 8;
        if (x < 0 || (padState[i].buttons & (N64_DL | N64_CL))) now |= 16;
        if (x > 0 || (padState[i].buttons & (N64_DR | N64_CR))) now |= 32;
    }
    return now;
}

static void run_controls(void) {
    int sel = 0, type = padLastType, prev = ~0, held = 0;
#ifdef N64RT_SCREENSHOTS
    int frames = 0;
#endif
    controls_draw(type, sel);
    while (quitRequest == QUIT_NONE) {
        int now, pressed, n;
        VIDEO_WaitVSync();
        mainBeat++;
        scan_pads();
        now = menu_keys();
#ifdef N64RT_SCREENSHOTS
        if (testMenuScript > 1) {
            now = test_menu_keys();
        } else if (testMenuScript) {
            /* down to the fifth button, one step on, a screenshot, back */
            static const struct { int at, keys; } seq[] = { { 10, 2 }, { 20, 2 }, { 30, 2 }, { 40, 2 }, { 50, 32 }, { 90, 8 } };
            unsigned k;
            now = 0;
            for (k = 0; k < sizeof(seq) / sizeof(seq[0]); k++)
                if (frames >= seq[k].at && frames < seq[k].at + 4) now = seq[k].keys;
            if (frames == 70) plat_gfx_dump_xfb((const unsigned char *)menuXfb, 900002);
            frames++;
        }
#endif
        if (prev == ~0) prev = now;
        pressed = now & ~prev;
        /* A direction held down repeats: the lists are long. */
        held = now != 0 && now == prev ? held + 1 : 0;
#ifdef N64RT_SCREENSHOTS
        menu_alive("controls", sel, now, pressed);
#endif
        if (held >= 24 && held % 6 == 0) pressed |= now & (1 | 2 | 16 | 32);
        prev = now;
        if (type != padLastType) {
            type = padLastType;
            sel = 0;
            controls_draw(type, sel);
            continue; /* that press only turned to its page */
        }
        if (!pressed) continue;
        n = control_count(type);
        if (pressed & 1) sel = (sel + n + 1) % (n + 2);
        if (pressed & 2) sel = (sel + 1) % (n + 2);
        if (pressed & 8) return;
        if (sel < n && (pressed & (4 | 32))) padMap[type][sel] = control_step(type, sel, 1);
        else if (sel < n && (pressed & 16)) padMap[type][sel] = control_step(type, sel, -1);
        else if (sel == n && (pressed & 4)) pad_defaults(type);
        else if (sel == n + 1 && (pressed & 4)) return;
        controls_draw(type, sel);
    }
}

static void run_menu(void) {
    int sel = 0, prev = ~0, open = 1, frames = 0, changed;

    plat_menu_showing = 1;
    audioPaused = 1;
    apply_motors(1);
    if (viBlackOn) { /* the menu shows even while the game has the screen black */
        viBlackOn = 0;
        VIDEO_SetBlack(false);
    }
    text_open();
    menu_draw(sel);
    VIDEO_SetNextFramebuffer(menuXfb);
    VIDEO_Flush();

    while (open && quitRequest == QUIT_NONE) {
        int now, pressed;
        VIDEO_WaitVSync();
        mainBeat++;
        scan_pads();
        now = menu_keys();
#ifdef N64RT_SCREENSHOTS
        if (testMenuScript > 1) {
            now = test_menu_keys();
        } else if (testMenuScript) {
            /* down, change (240p), down, change (aspect), down, change (speed),
               screenshot, then change video back, up to the controls page
               (past the top: exit, back, controls) and close */
            static const struct { int at, keys; } seq[] = { { 20, 4 }, { 40, 2 }, { 60, 4 }, { 80, 2 },
                                                           { 100, 4 }, { 160, 1 }, { 180, 1 }, { 200, 4 },
                                                           { 210, 4 }, { 220, 1 }, { 230, 1 }, { 240, 1 },
                                                           { 250, 4 }, { 270, 8 } };
            unsigned k;
            now = 0;
            for (k = 0; k < sizeof(seq) / sizeof(seq[0]); k++)
                if (frames >= seq[k].at && frames < seq[k].at + 4) now = seq[k].keys;
            if (frames == 130) plat_gfx_dump_xfb((const unsigned char *)menuXfb, 900001);
        }
#endif
        (void)frames;
        frames++;
        if (prev == ~0) prev = now; /* ignore whatever was held when the menu opened */
        pressed = now & ~prev;
        prev = now;
#ifdef N64RT_SCREENSHOTS
        menu_alive("settings", sel, now, pressed);
#endif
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
                case MENU_CONTROLS:
                    MAIN_STEP("the controls page");
                    run_controls();
                    MAIN_STEP("the settings menu");
                    prev = ~0; /* what closed it is still held */
                    break;
                case MENU_RESUME: open = 0; break;
                case MENU_EXIT: quitRequest = QUIT_TO_LOADER; break;
            }
        }
        menu_draw(sel);
    }

    MAIN_STEP("saving the settings");
    save_settings();
    MAIN_STEP("closing the settings menu");
    apply_aspect();
    /* Black until the game's first frame in a new mode: its last one has the
       old one's lines. */
    VIDEO_ClearFrameBuffer(wii_rmode_full, menuXfb, COLOR_BLACK);
    changed = apply_video_mode();
    plat_gfx_mode_changed();
    plat_log("n64rt: settings: video %s, aspect %d, speed %s", want240p == 2 ? "240p-sharp" : want240p ? "240p" : "auto", aspectSetting,
             fullSpeed ? "double" : "original");
    menuRequest = 0;
    audioPaused = 0;
    plat_menu_showing = 0;
    /* Back to the game's picture (its next frame would switch anyway). */
    if (!changed) {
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
extern unsigned int n64rt_frames_shown;
static int lastRandState;
static unsigned int lastFramesShown;
#ifdef N64RT_SCREENSHOTS
static unsigned long long lastProgress;
#endif

static void stall_watchdog(void) {
    int i;
    totalRetraces++;
    if (n64rt_rand_state != lastRandState || n64rt_frames_shown != lastFramesShown) {
        lastRandState = n64rt_rand_state;
        lastFramesShown = n64rt_frames_shown;
        stallRetraces = 0;
#ifdef N64RT_SCREENSHOTS
        lastProgress = gettime();
#endif
        return;
    }
    if (++stallRetraces >= 540) {
        extern void n64rt_sample_threads(void) __attribute__((weak));
        if (n64rt_sample_threads) n64rt_sample_threads();
    }
    if (stallRetraces != 600) return;
#ifdef N64RT_SCREENSHOTS
    /* Fast-forward's retraces are shorter than real ones: Scooby-Doo was
       taken for stopped while a new Controller Pak was written to the card. */
    if (gettime() - lastProgress < 10ULL * 60750000ULL) {
        stallRetraces = 599;
        return;
    }
#endif
    plat_report("---- stopped: %s, build %s", N64RT_GAME, N64RT_VERSION);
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

/* A CPU exception (an access to memory that is not there, mostly) used to end
   on the Wii library's own screen of numbers, which is gone with a button.
   Now what it says is on a screen a player can read and in the report file on
   the SD card, with the build, so that it can be traced to a line of the
   source (wii/tools/crash-lines.sh). */
#include <tuxedo/ppc/exception.h>
static PPCExcptPanicFn libraryPanic;
static volatile int crashed;
static char crashText[2048];
static int crashLen;
static void crash_line(const char *fmt, ...) {
    va_list ap;
    int left = (int)sizeof(crashText) - crashLen, n;
    if (left <= 1) return;
    va_start(ap, fmt);
    n = vsnprintf(crashText + crashLen, left, fmt, ap);
    va_end(ap);
    crashLen += n < left ? n : left - 1;
}
/* (either of the Wii's two memories: the threads' stacks are in the second) */
static int in_ram(u32 a) { return ((a >= 0x80000000u && a < 0x817ffff0u) || (a >= 0x90000000u && a < 0x93fffff0u)) && !(a & 3); }

/* Goes on from the exception, on a stack of its own, as the thread that
   crashed: the SD card needs interrupts and threads, which the exception's
   handler does not have. */
static u8 crashStack[32 * 1024] ATTRIBUTE_ALIGN(32);
static void crash_screen(void) {
    char when[32] = "";
    time_t now = time(NULL);
    FILE *f;
    int saved = 0;
    LWP_SetThreadPriority(LWP_THREAD_NULL, 120); /* over the game's other threads */
    strftime(when, sizeof(when), "%Y-%m-%d %H:%M", localtime(&now));
    fatal_open();
    OSReport("\x1b[2J\nThe game crashed (%s, build %s).\n\n%s\n", N64RT_GAME, N64RT_VERSION, crashText);
#ifdef N64RT_SCREENSHOTS
    /* Test builds: the same for the log (logcheck.py). Not from the handler:
       with its interrupts off, neither the network nor the SD card answers
       (a test on the Wii hung there, 2026-12-30). */
    fatalShown = 1;
    {
        extern void n64rt_report_current_thread(void) __attribute__((weak));
        char line[96], *from = crashText;
        while (*from) {
            int n = strcspn(from, "\n");
            snprintf(line, sizeof(line), "%.*s", n, from);
            plat_log("n64rt crash: %s", line);
            from += n + (from[n] != 0);
        }
        if (n64rt_report_current_thread != NULL) n64rt_report_current_thread();
        plat_test_sdlog("n64rt crash: end of report", 1);
    }
#endif
    f = reportPath[0] ? fopen(reportPath, "a") : NULL;
    if (f != NULL) {
        fprintf(f, "---- crash: %s, build %s, %s, retrace %u, video %s, fps %s, GPU lock-ups %u\n%s\n", N64RT_GAME, N64RT_VERSION,
                when, totalRetraces, want240p == 2 ? "240p-sharp" : want240p ? "240p" : "auto",
                n64rt_opt_interp ? "60" : "original", plat_gfx_hang_count(), crashText);
        saved = fclose(f) == 0;
    }
    if (saved)
        OSReport("This was also written to %s.\nPlease send that file, and say what you were doing,\n"
                 "to the project's issue page on GitHub.\n", reportPath);
    else OSReport("It could not be written to the SD card: please send a photo of this\nscreen instead.\n");
#ifdef N64RT_SCREENSHOTS
    consoleOn = 0;
    plat_gfx_dump_xfb((const unsigned char *)wii_xfb[0], 900003);
    consoleOn = 1;
#endif
    fatal_wait();
}

static void crash_panic(unsigned exid, PPCContext *ctx) {
    static const char *const names[] = { "", "reset", "machine check", "bad memory access", "bad jump", "", "misaligned access",
                                         "bad instruction" };
    u32 dar, *sp;
    int i;
    if (crashed) { /* the report itself crashed: the library's screen after all */
        if (libraryPanic != NULL) libraryPanic(exid, ctx);
        for (;;) {
        }
    }
    crashed = 1;
    __asm__ volatile("mfspr %0, 19" : "=r"(dar));
    crash_line("exception %u (%s) at pc %08x lr %08x\n(data address %08x, msr %08x)\n", exid,
               exid < sizeof(names) / sizeof(names[0]) ? names[exid] : "", (unsigned)ctx->pc, (unsigned)ctx->lr, (unsigned)dar,
               (unsigned)ctx->msr);
    for (i = 0; i < 32; i++) crash_line("r%-2d %08x%s", i, (unsigned)ctx->gpr[i], i % 5 == 4 || i == 31 ? "\n" : "  ");
    sp = (u32 *)ctx->gpr[1];
    crash_line("called from");
    for (i = 0; i < 21 && in_ram((u32)sp); i++) {
        u32 *next = (u32 *)sp[0];
        if (!in_ram((u32)next)) break;
        crash_line(" %08x%s", (unsigned)next[1], i % 6 == 5 && i < 20 ? "\n           " : "");
        sp = next;
    }
    crash_line("\n");
    /* In an interrupt (its handlers run with interrupts off, on the
       exceptions' own stack) there is no thread to go on as. */
    {
        extern u8 *__ppc_excpt_sp; /* that stack's top (libogc) */
        u32 top = (u32)__ppc_excpt_sp;
        if (ctx->gpr[1] <= top && ctx->gpr[1] > top - 16 * 1024 && libraryPanic != NULL) {
#ifdef N64RT_SCREENSHOTS
            SYS_Report("n64rt crash: in an interrupt: %s\n", crashText);
            if (testOnWii && *(volatile u32 *)0x80001804 == 0x53545542u && *(volatile u32 *)0x80001808 == 0x48415858u) {
                /* A test on the Wii: after a few seconds, back to the Homebrew
                   Channel through its reload stub ("STUBHAXX" at 0x80001804),
                   as exit() would, so the next test can be sent. */
                for (i = 0; i < 200000000; i++) __asm__ volatile("nop");
                ((void (*)(void))0x80001800)();
            }
#endif
            libraryPanic(exid, ctx);
        }
    }
    __asm__ volatile("mr %0,2" : "=r"(ctx->gpr[2])); /* the small data areas */
    __asm__ volatile("mr %0,13" : "=r"(ctx->gpr[13]));
    ctx->gpr[1] = ((u32)crashStack + sizeof(crashStack) - 64) & ~15u;
    *(u32 *)ctx->gpr[1] = 0;
    ctx->lr = 0;
    ctx->pc = (u32)crash_screen;
    ctx->msr |= 0x8002u; /* interrupts on, and an exception can be recovered from */
}
static void crash_catch(void) {
    libraryPanic = PPCExcptCurPanicFn;
    PPCExcptCurPanicFn = crash_panic;
}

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
static syswd_t hangAlarm;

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
    static int oldNotes;
    if (!netWanted || sdLogLock == LWP_MUTEX_NULL) return;
    if (!oldNotes) { /* an earlier test's, that had no connection left */
        FILE *f = fopen(NET_NOTES_FILE, "r");
        char line[200];
        oldNotes = 1;
        if (f != NULL) {
            while (fgets(line, sizeof(line), f) != NULL) {
                line[strcspn(line, "\n")] = 0;
                plat_log("n64rt net: from an earlier test: %s", line);
            }
            fclose(f);
            remove(NET_NOTES_FILE);
        }
        {
            int i;
            for (i = 0; i < testSendFiles; i++) {
                f = fopen(testSendFile[i], "r");
                plat_log("SENDFILE %s%s", testSendFile[i], f == NULL ? ": not there" : "");
                if (f == NULL) continue;
                if (fseek(f, 0, SEEK_END) == 0 && ftell(f) > 24 * 1024) {
                    fseek(f, -24 * 1024, SEEK_END);
                    fgets(line, sizeof(line), f);
                } else {
                    rewind(f);
                }
                while (fgets(line, sizeof(line), f) != NULL) {
                    line[strcspn(line, "\r\n")] = 0;
                    plat_log("SENDFILE | %s", line);
                }
                fclose(f);
            }
        }
    }
    LWP_MutexLock(sdLogLock);
    if (netSock + 1 != netSockCopy) {
        net_note("the socket's number was %d, now %d: written over?", (int)netSockCopy - 1, (int)netSock);
        netSock = netSockCopy - 1;
    }
    net_acks_locked();
    net_flush_locked();
    if (netSock < 0) {
        if (gettime() > netRetryAt) net_resume_locked();
    } else if (netAckSeen && netAcked < netTotal && gettime() - netAckTime > NET_UNCONFIRMED) {
        net_note("socket %d: the PC has %u of %u bytes, no news of more for 8 s", (int)netSock, netAcked, netTotal);
        net_resume_locked();
    }
    if (netSock >= 0) net_notes_locked();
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
    crash_catch();
#ifdef N64RT_PROFILE
    profile_start();
#endif

    VIDEO_Init();
    PAD_Init();
    WPAD_Init();
    SYS_SetPowerCallback(on_power);
    SYS_SetResetCallback(on_reset);
    WPAD_SetPowerButtonCallback(on_wiimote_power);

    preferredMode = wii_rmode = wii_rmode_full = VIDEO_GetPreferredMode(NULL);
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
    apply_aspect(); /* its "set aspect=" from the start, not from the first menu on */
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
#endif
    mainKThread = KThreadGetSelf();
    mainStarted = 1;
    {
        static lwp_t watch;
        LWP_CreateThread(&watch, freeze_watch, NULL, NULL, 16 * 1024, 121);
    }
    for (;;) {
        int busy = !fullSpeed && phase;
        phase ^= 1;
        MAIN_STEP("waiting for the retrace");
#ifdef N64RT_SCREENSHOTS
        if (n64rt_fast_forward)
            ff_wait();
        else
#endif
            VIDEO_WaitVSync();
        MAIN_STEP("the retrace's graphics");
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
        MAIN_STEP("the game's retrace (n64rt_retrace)");
        n64rt_retrace(busy);
        mainBeat++;
#ifdef N64RT_PROFILE
        if (totalRetraces % N64RT_PROFILE_EVERY == 0) profile_report();
#endif
#ifdef N64RT_SCREENSHOTS
        if (!COUNT_AT_POLL) test_count_step();
        test_count_stall();
        if (n64rt_fast_forward && testFrame >= testFfEnd) ff_stop();
        if (testOnWii) clock_hold();
        MAIN_STEP("sending the log");
        if (totalRetraces % 60 == 0) net_flush_now();
        if (testDebugWedge && testFrame >= testDebugWedge) {
            testDebugWedge = 0;
            netWedgeNow = 1;
        }
        if (testDebugMute && testFrame >= testDebugMute) {
            testDebugMute = 0;
            netMuted = 1;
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
        MAIN_STEP("saving");
        if (saveDirty && totalRetraces - saveLastRetrace >= SAVE_FLUSH_RETRACES) save_flush();
        if (menuRequest) {
            MAIN_STEP("the settings menu");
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
