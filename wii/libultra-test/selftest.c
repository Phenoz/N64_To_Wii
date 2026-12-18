/*
 * A stand-in "game" that exercises wii/n64rt/shim_libultra.c the way a real
 * one does: boot thread, worker threads with different priorities, blocking
 * message queues, the retrace event, a cartridge read, a graphics task and the
 * controller read. Prints one line per check and a final verdict to the debug
 * log (wii/run-headless.sh shows them).
 */
#include <ultra64.h>

#include "plat.h"

/* No variables at fixed N64 addresses in this test (see gen_layout.py). */
const unsigned int n64rt_bss_runs[][2] = { { 0, 0 } };

/* No audio in this test. */
void n64rt_audio_render(short *out, int frames) { bzero(out, frames * 2 * sizeof(short)); }
int n64rt_audio_active_voices(void) { return 0; }

static int passed, failed;
static void check(const char *what, int ok) {
    plat_log("SELFTEST %s: %s", ok ? "ok  " : "FAIL", what);
    if (ok) passed++; else failed++;
}

static OSThread producerThread, consumerThread, viThread, spinThread;
static OSMesgQueue pipeQ, doneQ, viQ, ioQ, spQ, dpQ, siQ;
static OSMesg pipeBuf[4], doneBuf[4], viBuf[4], ioBuf[2], spBuf[2], dpBuf[2], siBuf[2];
static volatile unsigned int consumedSum, consumedCount, retraces, spins, maxQueued;
static volatile int order[8], orderCount;

#define MESSAGES 2000

static void producer(void *arg) {
    unsigned int i;
    (void)arg;
    for (i = 1; i <= MESSAGES; i++) osSendMesg(&pipeQ, (OSMesg)i, OS_MESG_BLOCK);
    osSendMesg(&doneQ, (OSMesg)1, OS_MESG_BLOCK);
    for (;;) osStopThread(NULL);
}

static void consumer(void *arg) {
    (void)arg;
    for (;;) {
        OSMesg m;
        osRecvMesg(&pipeQ, &m, OS_MESG_BLOCK);
        if ((unsigned int)pipeQ.validCount > maxQueued) maxQueued = pipeQ.validCount;
        consumedSum += (unsigned int)m;
        if (++consumedCount == MESSAGES) osSendMesg(&doneQ, (OSMesg)2, OS_MESG_BLOCK);
    }
}

static void vi_thread(void *arg) {
    (void)arg;
    for (;;) {
        OSMesg m;
        osRecvMesg(&viQ, &m, OS_MESG_BLOCK);
        if (m == (OSMesg)0x5) retraces++;
    }
}

/* Lowest priority, never blocks: must not stop anything else from running. */
static void spinner(void *arg) {
    (void)arg;
    for (;;) spins++;
}

static const Gfx emptyList[] = { gsDPFullSync(), gsSPEndDisplayList() };

void selftest_entry(void *arg) {
    OSMesg m;
    OSIoMesg io;
    OSTask task;
    OSContPad pads[4];
    OSContStatus status[4];
    u8 pattern = 0;
    static u8 header[0x40];
    unsigned int r0, i;
    (void)arg;

    osInitialize();
    osCreateMesgQueue(&pipeQ, pipeBuf, 4);
    osCreateMesgQueue(&doneQ, doneBuf, 4);
    osCreateMesgQueue(&viQ, viBuf, 4);
    osCreateMesgQueue(&ioQ, ioBuf, 2);
    osCreateMesgQueue(&spQ, spBuf, 2);
    osCreateMesgQueue(&dpQ, dpBuf, 2);
    osCreateMesgQueue(&siQ, siBuf, 2);

    /* Non-blocking calls on empty and full queues. */
    check("receive from an empty queue does not block", osRecvMesg(&doneQ, &m, OS_MESG_NOBLOCK) == -1);
    for (i = 0; i < 4; i++) osSendMesg(&doneQ, (OSMesg)(i + 10), OS_MESG_NOBLOCK);
    check("send to a full queue does not block", osSendMesg(&doneQ, (OSMesg)99, OS_MESG_NOBLOCK) == -1);
    osJamMesg(&pipeQ, (OSMesg)7, OS_MESG_NOBLOCK);
    osRecvMesg(&doneQ, &m, OS_MESG_BLOCK);
    check("messages come out in order", m == (OSMesg)10);
    for (i = 0; i < 3; i++) osRecvMesg(&doneQ, &m, OS_MESG_BLOCK);
    osRecvMesg(&pipeQ, &m, OS_MESG_BLOCK);
    check("jammed message is received", m == (OSMesg)7);

    /* Threads: a producer blocking on a 4-slot queue and a consumer. */
    osCreateThread(&spinThread, 20, spinner, NULL, NULL, 1);
    osStartThread(&spinThread);
    osCreateThread(&consumerThread, 21, consumer, NULL, NULL, 9);
    osStartThread(&consumerThread);
    osCreateThread(&producerThread, 22, producer, NULL, NULL, 8);
    osStartThread(&producerThread);
    osRecvMesg(&doneQ, &m, OS_MESG_BLOCK);
    osRecvMesg(&doneQ, &m, OS_MESG_BLOCK);
    check("2000 messages through a 4-slot queue, all received", consumedCount == MESSAGES);
    check("sum of the messages is right", consumedSum == MESSAGES * (MESSAGES + 1) / 2);
    check("queue never held more than its size", maxQueued <= 4);
    check("thread priorities read back", osGetThreadPri(&consumerThread) == 9 && osGetThreadId(&producerThread) == 22);

    /* Retrace event. */
    osViSetEvent(&viQ, (OSMesg)0x5, 1);
    osCreateThread(&viThread, 4, vi_thread, NULL, NULL, 10);
    osStartThread(&viThread);
    /* Wait below the retrace thread's priority (a higher-priority busy wait
       would starve it, on a real N64 too) but above the spinner's. */
    osSetThreadPri(NULL, 5);
    r0 = retraces;
    while (retraces < r0 + 30) {}
    check("30 retrace messages reached a higher-priority thread", retraces >= r0 + 30);

    /* Cartridge read with completion message. */
    io.hdr.pri = OS_MESG_PRI_NORMAL;
    io.hdr.retQueue = &ioQ;
    io.dramAddr = header;
    io.devAddr = 0;
    io.size = sizeof(header);
    osEPiStartDma(osCartRomInit(), &io, OS_READ);
    osRecvMesg(&ioQ, &m, OS_MESG_BLOCK);
    check("cartridge read returns the ROM header", m == (OSMesg)&io && header[0] == 0x80 && header[1] == 0x37 &&
                                                       header[2] == 0x12 && header[3] == 0x40);
    osPiStartDma(&io, OS_MESG_PRI_NORMAL, OS_READ, 0x10000020, header, 0x14, &ioQ);
    osRecvMesg(&ioQ, &m, OS_MESG_BLOCK);
    check("cartridge read by bus address returns the game title", header[0] >= 0x20 && header[0] < 0x7F);

    /* Graphics task and its two completion events. */
    osSetEventMesg(OS_EVENT_SP, &spQ, (OSMesg)0x6);
    osSetEventMesg(OS_EVENT_DP, &dpQ, (OSMesg)0x8);
    bzero(&task, sizeof(task));
    task.t.type = M_GFXTASK;
    task.t.data_ptr = (u64 *)emptyList;
    task.t.data_size = sizeof(emptyList);
    osSpTaskLoad(&task);
    osSpTaskStartGo(&task);
    check("graphics task: RSP-done event", osRecvMesg(&spQ, &m, OS_MESG_BLOCK) == 0 && m == (OSMesg)0x6);
    check("graphics task: RDP-done event", osRecvMesg(&dpQ, &m, OS_MESG_BLOCK) == 0 && m == (OSMesg)0x8);

    /* Controllers. */
    osContInit(&siQ, &pattern, status);
    osContStartReadData(&siQ);
    osRecvMesg(&siQ, &m, OS_MESG_BLOCK);
    osContGetReadData(pads);
    check("controller in port 1 is reported", (pattern & 1) && pads[0].errno == 0);

    plat_log("SELFTEST %s: %d passed, %d failed", failed ? "FAILED" : "PASSED", passed, failed);

    /* Become the idle thread, as a game's boot code does. */
    osSetThreadPri(NULL, 0);
    for (;;) {}
}
