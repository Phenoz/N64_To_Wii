/*
 * libultra for games that use the N64 operating system directly (threads,
 * message queues, events, device managers) instead of NuSystem.
 *
 * The game's own scheduler, audio and controller threads run unchanged as
 * platform threads. What the hardware and the OS did is done here:
 *   - threads and message queues map onto the platform's threads and wait
 *     queues, with N64 priorities preserved in order;
 *   - "interrupt" events (retrace, RSP task done, RDP done, controller, ...)
 *     are posted to the queues the game registered for them;
 *   - an RSP graphics task is a display list for the interpreter, run on the
 *     spot; cartridge reads copy out of the ROM image; and so on.
 *
 * Compiled against the game's own libultra headers. Per game, the build
 * defines N64RT_GAME_ENTRY, the function the N64 boot code jumps to.
 */
#include <ultra64.h>

#include "gfx.h"
#include "plat.h"

/* See plat.h: the game schedules its own frames. */
const int n64rt_has_speed_setting = 0;

void *memcpy(void *dst, const void *src, unsigned int n);

#ifndef N64RT_GAME_ENTRY
#error "define N64RT_GAME_ENTRY to the game's entry function"
#endif
extern void N64RT_GAME_ENTRY(void *);

/* Test builds use a value that changes once per game step as their clock: the
   game's own frame counter if the build names it (N64RT_TICK_ADDR, an N64
   address, which gen_layout.py makes valid here too), else frames presented. */
int n64rt_rand_state;

/* ------------------------------------------------------------------ */
/* Threads                                                              */
/* ------------------------------------------------------------------ */

#define MAX_THREADS 32
typedef struct {
    OSThread *os;
    void *plat; /* NULL until started */
    void (*entry)(void *);
    void *arg;
    int stopped;
    /* What the thread is blocked on, for hang reports (n64rt_report_threads). */
    OSMesgQueue *waitQueue;
    void *waitCaller;
    int waitSend;
} ThreadSlot;
static ThreadSlot threads[MAX_THREADS];

/* N64 priorities are 0 (idle) to 255; games use a handful of small values
   and the system managers the top ones. Keep the order, fit the range. */
static int map_pri(OSPri pri) {
    if (pri <= 0) return 1;
    if (pri > 127) return 90;
    return 10 + (pri * 75) / 127;
}

static ThreadSlot *slot_for(OSThread *t) {
    int i;
    void *self;
    if (t != NULL) {
        for (i = 0; i < MAX_THREADS; i++)
            if (threads[i].os == t) return &threads[i];
        return NULL;
    }
    self = plat_thread_self();
    for (i = 0; i < MAX_THREADS; i++)
        if (threads[i].os != NULL && threads[i].plat == self) return &threads[i];
    return NULL;
}

void osCreateThread(OSThread *t, OSId id, void (*entry)(void *), void *arg, void *sp, OSPri pri) {
    unsigned int lock = plat_lock();
    int i;
    (void)sp;
    for (i = 0; i < MAX_THREADS && threads[i].os != NULL && threads[i].os != t; i++) {}
    if (i == MAX_THREADS) plat_fatal("n64rt: too many threads");
    threads[i].os = t;
    threads[i].plat = NULL;
    threads[i].entry = entry;
    threads[i].arg = arg;
    threads[i].stopped = 0;
    t->id = id;
    t->priority = pri;
    plat_unlock(lock);
}

void osStartThread(OSThread *t) {
    ThreadSlot *s = slot_for(t);
    if (s == NULL) return;
    if (s->plat == NULL) {
        s->stopped = 0;
        /* The new thread may run at once and look itself up: fill in the
           handle under the lock. */
        unsigned int lock = plat_lock();
        s->plat = plat_thread_start(s->entry, s->arg, map_pri(t->priority));
        plat_unlock(lock);
    } else if (s->stopped) {
        s->stopped = 0;
        plat_thread_resume(s->plat);
    }
}

/* Stops the calling thread, or another one: some games stop their audio
   thread from the game thread as a lock around shared sound state, and
   restart it with osStartThread. */
void osStopThread(OSThread *t) {
    ThreadSlot *s = slot_for(t);
    if (s == NULL) return;
    if (s->plat == plat_thread_self()) {
        s->stopped = 1;
        plat_thread_stop_self();
        return;
    }
    if (s->stopped) return;
    s->stopped = 1;
    if (s->plat != NULL) plat_thread_suspend(s->plat);
}

/* Stops a thread for good and frees its slot (its stack is the game's). */
void osDestroyThread(OSThread *t) {
    ThreadSlot *s = slot_for(t);
    if (s == NULL) return;
    if (s->plat == plat_thread_self()) {
        s->os = NULL;
        for (;;) plat_thread_stop_self();
    }
    if (!s->stopped && s->plat != NULL) plat_thread_suspend(s->plat);
    s->os = NULL;
}

void osSetThreadPri(OSThread *t, OSPri pri) {
    ThreadSlot *s = slot_for(t);
    if (s == NULL) return;
    s->os->priority = pri;
    if (s->plat != NULL) plat_thread_set_prio(s->plat, map_pri(pri));
}

OSPri osGetThreadPri(OSThread *t) {
    ThreadSlot *s = slot_for(t);
    return s != NULL ? s->os->priority : 0;
}

OSId osGetThreadId(OSThread *t) {
    ThreadSlot *s = slot_for(t);
    return s != NULL ? s->os->id : 0;
}

void osYieldThread(void) { plat_thread_yield(); }

/* ------------------------------------------------------------------ */
/* Message queues                                                       */
/* ------------------------------------------------------------------ */

/* The two thread-list fields of OSMesgQueue hold the platform wait queues for
   receivers and senders; games only look at the counts. */

/* Threads waiting on any message queue (for a message, or for room) all
   sleep on one platform wait queue, and every send or receive wakes them to
   check their own queue again. A platform queue per OSMesgQueue ran out:
   libogc has a few dozen, and games create message queues all the time
   (Dr. Mario 64 makes one for every timer wait, each frame of a game); past
   the limit waits did not block and the program eventually locked up. */
static void *mesgWaitQueue;

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 count) {
    unsigned int lock = plat_lock();
    if (mesgWaitQueue == NULL) mesgWaitQueue = plat_waitq_new();
    plat_unlock(lock);
    mq->mtqueue = (OSThread *)mesgWaitQueue;
    mq->fullqueue = (OSThread *)mesgWaitQueue;
    mq->validCount = 0;
    mq->first = 0;
    mq->msgCount = count;
    mq->msg = msg;
}

static void note_wait(OSMesgQueue *mq, void *caller, int send) {
    ThreadSlot *t = slot_for(NULL);
    if (t != NULL) {
        t->waitQueue = mq;
        t->waitCaller = caller;
        t->waitSend = send;
    }
}

static void report_vi(void);
/* A game build can add its own lines to the hang report. */
extern void n64rt_game_report(void) __attribute__((weak));

/* Where each game thread is blocked: for the hang report. */
/* For a crash log: which N64 thread is running (its id and entry). */
void n64rt_report_current_thread(void) {
    void *self = plat_thread_self();
    int i;
    for (i = 0; i < MAX_THREADS; i++)
        if (threads[i].os != NULL && threads[i].plat == self)
            plat_log("n64rt crash: in N64 thread %d (entry %p, priority %d)", (int)threads[i].os->id,
                     (void *)threads[i].entry, (int)threads[i].os->priority);
}

/* For hang reports: the last task started, and the completion events. */
static OSTask *lastTaskStarted;
static unsigned int tasksStarted, tasksFinished;

/* Where the threads that are not waiting were, sampled once a retrace for the
   last second before a stall is reported (plat_wii.c): the places a busy
   thread loops through. */
#define WHERE_MAX 32
static struct { int id; unsigned int pc, lr; } whereSeen[WHERE_MAX];
static int whereCount;

void n64rt_sample_threads(void) {
    int i, k;
    for (i = 0; i < MAX_THREADS; i++) {
        ThreadSlot *t = &threads[i];
        unsigned int pc, lr;
        if (t->os == NULL || t->waitQueue != NULL || t->stopped || t->plat == NULL) continue;
        if (!plat_thread_where(t->plat, &pc, &lr)) continue;
        for (k = 0; k < whereCount; k++)
            if (whereSeen[k].pc == pc && whereSeen[k].lr == lr && whereSeen[k].id == (int)t->os->id) break;
        if (k == whereCount && whereCount < WHERE_MAX) {
            whereSeen[k].id = (int)t->os->id;
            whereSeen[k].pc = pc;
            whereSeen[k].lr = lr;
            whereCount++;
        }
    }
}

void n64rt_report_threads(void) {
    int i;
    report_vi();
    plat_report("  tasks: %u started, %u graphics finished; last %p (type %u)", tasksStarted, tasksFinished,
                (void *)lastTaskStarted, lastTaskStarted ? (unsigned)lastTaskStarted->t.type : 0);
    if (n64rt_game_report != NULL) n64rt_game_report();
    for (i = 0; i < MAX_THREADS; i++) {
        ThreadSlot *t = &threads[i];
        if (t->os == NULL) continue;
        if (t->waitQueue != NULL)
            plat_report("  thread %d (priority %d): waiting to %s queue %p (%d of %d), called from %p", (int)t->os->id,
                        (int)t->os->priority, t->waitSend ? "send to" : "receive from", (void *)t->waitQueue,
                        (int)t->waitQueue->validCount, (int)t->waitQueue->msgCount, t->waitCaller);
        else
            plat_report("  thread %d (priority %d): %s", (int)t->os->id, (int)t->os->priority,
                        t->stopped ? "stopped" : "running or waiting elsewhere");
        {
            unsigned int pc, lr;
            if (t->plat != NULL && plat_thread_where(t->plat, &pc, &lr))
                plat_report("    last at pc %08x, lr %08x", pc, lr);
        }
    }
    if (whereCount > 0) {
        plat_report("  busy threads seen in the last second (thread: pc, lr):");
        for (i = 0; i < whereCount; i++)
            plat_report("    %d: %08x, %08x", whereSeen[i].id, whereSeen[i].pc, whereSeen[i].lr);
    }
}

static s32 put_mesg(OSMesgQueue *mq, OSMesg msg, s32 flag, int front, void *caller) {
    unsigned int lock = plat_lock();
    while (mq->validCount >= mq->msgCount) {
        if (flag == OS_MESG_NOBLOCK) {
            plat_unlock(lock);
            return -1;
        }
        note_wait(mq, caller, 1);
        plat_waitq_sleep(mq->fullqueue);
        note_wait(NULL, NULL, 0);
    }
    if (front) {
        mq->first = (mq->first + mq->msgCount - 1) % mq->msgCount;
        mq->msg[mq->first] = msg;
    } else {
        mq->msg[(mq->first + mq->validCount) % mq->msgCount] = msg;
    }
    mq->validCount++;
    plat_waitq_wake_all(mq->mtqueue);
    plat_unlock(lock);
    return 0;
}

s32 osSendMesg(OSMesgQueue *mq, OSMesg msg, s32 flag) {
    if (mq == NULL) {
        plat_log("n64rt: osSendMesg to a NULL queue from %p", __builtin_return_address(0));
        return -1;
    }
    return put_mesg(mq, msg, flag, 0, __builtin_return_address(0));
}
s32 osJamMesg(OSMesgQueue *mq, OSMesg msg, s32 flag) { return put_mesg(mq, msg, flag, 1, __builtin_return_address(0)); }

s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag) {
    unsigned int lock;
    if (mq == NULL) {
        plat_log("n64rt: osRecvMesg on a NULL queue from %p", __builtin_return_address(0));
        return -1;
    }
    lock = plat_lock();
    while (mq->validCount == 0) {
        if (flag == OS_MESG_NOBLOCK) {
            plat_unlock(lock);
            return -1;
        }
        note_wait(mq, __builtin_return_address(0), 0);
        plat_waitq_sleep(mq->mtqueue);
        note_wait(NULL, NULL, 0);
    }
    if (msg != NULL) *msg = mq->msg[mq->first];
    mq->first = (mq->first + 1) % mq->msgCount;
    mq->validCount--;
    plat_waitq_wake_all(mq->fullqueue);
    plat_unlock(lock);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Events                                                               */
/* ------------------------------------------------------------------ */

static struct {
    OSMesgQueue *mq;
    OSMesg msg;
} events[OS_NUM_EVENTS];

void osSetEventMesg(OSEvent e, OSMesgQueue *mq, OSMesg msg) {
    if (e < OS_NUM_EVENTS) {
        events[e].mq = mq;
        events[e].msg = msg;
    }
}

static void post_event(OSEvent e) {
    if (events[e].mq != NULL) osSendMesg(events[e].mq, events[e].msg, OS_MESG_NOBLOCK);
}

/* The audio interface's interrupt: the audio output (audio_naudio.c, games
   built with N64RT_AI_FIFO_STATUS) posts it each time it has played one of
   the game's buffers, as the N64's AI did when its FIFO had room again.
   Turok 2's audio manager makes its frames on it (and otherwise only every
   21st retrace). */
void n64rt_ai_event(void) { post_event(OS_EVENT_AI); }

/* Task completions (SP, DP) must reach the game: a scheduler that misses
   one waits for that task for ever. They are posted by the scheduler's own
   thread, so they cannot wait for room; when the queue is full (retraces
   piled up while a task took long, as when the GPU had to be reset on a
   real Wii) they are kept and delivered before the next retrace message. */
static unsigned int pendingEvents[OS_NUM_EVENTS];
static void flush_pending_events(void) {
    unsigned int lock = plat_lock(); /* the retrace and the scheduler's thread both come here */
    OSEvent e;
    for (e = OS_EVENT_SP; e <= OS_EVENT_DP; e++)
        while (pendingEvents[e] > 0 && events[e].mq != NULL &&
               osSendMesg(events[e].mq, events[e].msg, OS_MESG_NOBLOCK) == 0)
            pendingEvents[e]--;
    plat_unlock(lock);
}
static void post_completion(OSEvent e) {
    unsigned int lock;
    int held = 0;
    flush_pending_events();
    lock = plat_lock();
    if (events[e].mq != NULL && (pendingEvents[e] > 0 || osSendMesg(events[e].mq, events[e].msg, OS_MESG_NOBLOCK) != 0))
        held = pendingEvents[e]++ == 0;
    plat_unlock(lock);
    if (held) plat_log("n64rt: a task completion waits for room in a full queue");
}

/* ------------------------------------------------------------------ */
/* Video interface                                                      */
/* ------------------------------------------------------------------ */

static OSMesgQueue *viQueue;
static OSMesg viMsg;
static u32 viRetraceCount = 1, viCounter;
static void *viCurrent, *viNext;
static volatile int viSwapPending;
unsigned int n64rt_frames_shown; /* for the freeze detector (plat_wii.c) */
static unsigned int statRetraces, statGfxTasks, statSwaps, statRomReads, statRomBytes;

/* Weak: a game that builds libultra's own table (vitbl.c, for
   N64RT_VI_SIZE) has the real modes. */
__attribute__((weak)) OSViMode osViModeTable[56];
s32 osTvType = 1; /* OS_TV_NTSC */
/* 4 MB of N64 RAM (no Expansion Pak): the game's memory ends where the Wii
   program begins. Without this definition the name resolved to its N64
   address, 0x80000318, which on the Wii is the system's own data
   (Pilotwings 64 took its value as the size of its memory). */
#ifndef N64RT_RAM_SIZE
#define N64RT_RAM_SIZE 0x400000
#endif
u32 osMemSize = N64RT_RAM_SIZE;

void osCreateViManager(OSPri pri) { (void)pri; }
/* Whether the game's video mode is interlaced (480i on the N64: the VI's
   serrate bit) or progressive (240p), logged when it changes, to tell which
   games may be offered the 240p setting (N64RT_NO_240P). */
extern OSViMode osViModeTable[];
static void vi_note_mode(OSViMode *mode) {
    static int last = -1;
    int interlaced = (mode->comRegs.ctrl & 0x40) != 0;
    unsigned int idx = (unsigned int)(mode - osViModeTable);
    /* The runtime's own table is empty: only a mode's place in it is used.
       Of each 14, LPN1, LAN1, LPN2 and LAN2 (0, 2, 4, 6) are progressive. */
    if (mode->comRegs.width == 0 && idx < 56) interlaced = !((idx % 14) < 8 && (idx % 2) == 0);
    if (interlaced != last) {
        plat_log("n64rt: game video mode %s (%u wide, y scale 0x%x)", interlaced ? "interlaced (480i)" : "progressive (240p)",
                 (unsigned)mode->comRegs.width, (unsigned)(mode->fldRegs[0].yScale & 0xFFF));
        last = interlaced;
    }
}
#ifdef N64RT_VI_SIZE
/* The frame's visible size from the video mode, as the VI scales it to the
   TV: xScale and yScale are 2.10 fixed point (frame pixels per output pixel,
   640 x 240 output per field). A game may draw 512 x 384 in a
   hi-res mode it edits (xScale 0x340, yScale 0x66C). */
extern void n64rt_gfx_vi_size(int w, int h);
/* The VI reads the mode at every retrace, so a game can edit the mode after
   setting it: Rugrats: Scavenger Hunt sets libultra's LPN1 and then makes it
   512 wide (width 0x200, xScale 0x333). N64RT_VI_SIZE_LIVE: the size is
   read again at every swap. Not for every game: Turok 2 changes its mode's
   height between swaps (392 and 360 lines read that way), and its pictures
   match the original's with the size it set. */
static OSViMode *viMode;
static void vi_mode_size(void) {
    OSViMode *mode = viMode;
    int w, h;
    if (mode == NULL) return;
    w = (int)((640u * (mode->comRegs.xScale & 0xFFF) + 512u) / 1024u);
    if (w > (int)mode->comRegs.width) w = (int)mode->comRegs.width;
    h = (int)(240u * (mode->fldRegs[0].yScale & 0xFFF) / 1024u) & ~7;
    if (w >= 256 && h >= 200) n64rt_gfx_vi_size(w, h);
}
/* As libultra's, setting a mode also ends osViBlack (its state is replaced:
   a game may show its first screen that way). */
void osViSetMode(OSViMode *mode) {
    if (mode == NULL) return;
    plat_vi_black(0);
    vi_note_mode(mode);
    viMode = mode;
    vi_mode_size();
}
#else
void osViSetMode(OSViMode *mode) {
    if (mode == NULL) return;
    plat_vi_black(0);
    vi_note_mode(mode);
}
#endif
void osViSetSpecialFeatures(u32 func) { (void)func; }
void osViSetYScale(f32 scale) { (void)scale; } /* the picture is scaled to the TV anyway */
void osViBlack(u8 active) { plat_vi_black(active != 0); }
static void report_vi(void) {
    plat_report("  retrace messages go to queue %p (%d of %d), every %u retraces", (void *)viQueue,
                viQueue ? (int)viQueue->validCount : 0, viQueue ? (int)viQueue->msgCount : 0, viRetraceCount);
}
void osViSetEvent(OSMesgQueue *mq, OSMesg msg, u32 retraceCount) {
    viQueue = mq;
    viMsg = msg;
    viRetraceCount = retraceCount ? retraceCount : 1;
}
/* The picture is one buffer here where the N64 had two: a finished frame must
   be copied out before the next one is drawn over it. The game may start the
   next frame before the retrace (Snowboard Kids' split screen does, and its
   swapped frames came out black), so the copy happens at whichever comes
   first: the next display task, or the retrace. It is never waited for a
   retrace: that changes the game's own frame pacing. */
static volatile int swapCopy;  /* 0 nothing to copy, 1 a frame waits, 2 copying */
static void *swapCopyQueue;    /* threads waiting for a copy in progress */
static unsigned int copiesDeferred;
static unsigned int tasksSinceCopy; /* display tasks */
static unsigned int statRepeats;    /* swaps that showed the last picture again */

/* Returns 0 if the retrace's copy has to wait for the next retrace: a game
   thread is drawing a display task (plat_gfx_busy). The GPU's command stream
   takes one writer at a time; a copy from the retrace (the platform's
   thread, which preempts the game's) landing in the middle of a game
   thread's triangle corrupted the stream, and the GPU locked up on the Wii.
   A game thread (wait 0) leaves plat_gfx_busy set: it draws a task next, and
   osSpTaskStartGo clears it when the task is drawn. */
static int copy_swapped_frame(int wait) {
    unsigned int lock = plat_lock();
    if (swapCopyQueue == NULL) swapCopyQueue = plat_waitq_new();
    if (wait && (swapCopy == 2 || (swapCopy == 1 && plat_gfx_busy))) {
        /* The retrace never waits for a game thread: a copy in progress
           shows the frame anyway, and one held up by a task in progress
           happens at the next retrace (or that thread's next task). With
           nothing to copy (the game thread copied it at its task's start)
           the swap is done, drawing or not. */
        int deferred = swapCopy == 1;
        if (deferred) copiesDeferred++;
        plat_unlock(lock);
        return !deferred;
    }
    while (swapCopy == 2) plat_waitq_sleep(swapCopyQueue);
    if (!wait) plat_gfx_busy = 1;
    if (swapCopy == 1) {
        swapCopy = 2;
        plat_unlock(lock);
        if (n64rt_gfx_is_repeat(viNext, tasksSinceCopy)) {
            statRepeats++;
            plat_gfx_keep_frame(); /* a screenshot may be due */
        } else {
            n64rt_gfx_swap(wait);
            tasksSinceCopy = 0;
        }
        statSwaps++; /* repeats too: a clock for some games' random numbers */
        n64rt_frames_shown++;
        lock = plat_lock();
        swapCopy = 0;
        plat_waitq_wake_all(swapCopyQueue);
    }
    plat_unlock(lock);
    return 1;
}

void osViSwapBuffer(void *fb) {
    unsigned int lock;
#ifdef N64RT_VI_SIZE_LIVE
    vi_mode_size();
#endif
    n64rt_gfx_note_framebuffer(fb);
    lock = plat_lock();
    viNext = fb;
    viSwapPending = 1;
    swapCopy = 1;
    plat_unlock(lock);
}
void *osViGetCurrentFramebuffer(void) { return viCurrent; }
void *osViGetNextFramebuffer(void) { return viNext; }

/* contpak.c, in games that save to a Controller Pak. */
extern void n64rt_pak_flush(void) __attribute__((weak));

/* Called by the platform once per vertical retrace. */
void n64rt_retrace(int stepBusy) {
    (void)stepBusy; /* pacing is the game scheduler's business on this layer */
    statRetraces++;
    if (n64rt_pak_flush != NULL) n64rt_pak_flush();
#ifdef N64RT_TICK_ADDR
    n64rt_rand_state = *(volatile int *)N64RT_TICK_ADDR;
#else
    n64rt_rand_state = (int)statSwaps;
#endif
    if (viSwapPending && copy_swapped_frame(1)) {
        /* The frame the game drew becomes visible at this retrace. */
        viSwapPending = 0;
        viCurrent = viNext;
    }
    flush_pending_events(); /* before the retrace message: they happened first */
    if (viQueue != NULL && ++viCounter >= viRetraceCount) {
        viCounter = 0;
        osSendMesg(viQueue, viMsg, OS_MESG_NOBLOCK);
    }
    if ((statRetraces % 60) == 0) {
        plat_log("n64rt: retrace %u  gfx tasks %u  swaps %u  rom reads %u (%u KB)  copies deferred %u  shown %u  repeated %u", statRetraces,
                 statGfxTasks, statSwaps, statRomReads, statRomBytes >> 10, copiesDeferred, plat_gfx_shown_count(), statRepeats);
    }
}

/* ------------------------------------------------------------------ */
/* RSP tasks                                                            */
/* ------------------------------------------------------------------ */

/* The game's markers for the S2DEX and F3DEX 1.x microcodes, if it has them. */
extern long long int gspS2DEX_fifoTextStart[] __attribute__((weak));
extern long long int gspF3DEX_fifoTextStart[] __attribute__((weak));
extern long long int gspFast3DTextStart[] __attribute__((weak));
extern long long int gspFast3D_fifoTextStart[] __attribute__((weak));
extern long long int gspF3DLX_fifoTextStart[] __attribute__((weak));
extern long long int rspF3DDKRXbusStart[] __attribute__((weak));
extern long long int rspF3DDKRFifoStart[] __attribute__((weak));
/* Perfect Dark's build defines this beside its gspTextStart. */
extern long long int n64rt_f3dpd_text[] __attribute__((weak));
extern long long int n64rt_f3dtri4_text[] __attribute__((weak));

static int task_microcode(const OSTask *task) {
    const void *u = (const void *)task->t.ucode;
    if (gspS2DEX_fifoTextStart != NULL && u == (const void *)gspS2DEX_fifoTextStart) return N64RT_UCODE_S2DEX;
    if (n64rt_f3dpd_text != NULL && u == (const void *)n64rt_f3dpd_text) return N64RT_UCODE_F3DPD;
    if (n64rt_f3dtri4_text != NULL && u == (const void *)n64rt_f3dtri4_text) return N64RT_UCODE_F3DTRI4;
    if ((rspF3DDKRXbusStart != NULL && u == (const void *)rspF3DDKRXbusStart) ||
        (rspF3DDKRFifoStart != NULL && u == (const void *)rspF3DDKRFifoStart))
        return N64RT_UCODE_F3DDKR;
    if ((gspFast3DTextStart != NULL && u == (const void *)gspFast3DTextStart) ||
        (gspFast3D_fifoTextStart != NULL && u == (const void *)gspFast3D_fifoTextStart))
        return N64RT_UCODE_FAST3D;
    if ((gspF3DEX_fifoTextStart != NULL && u == (const void *)gspF3DEX_fifoTextStart) ||
        (gspF3DLX_fifoTextStart != NULL && u == (const void *)gspF3DLX_fifoTextStart))
        return N64RT_UCODE_F3DEX;
    return N64RT_UCODE_F3DEX2;
}

static OSTask *loadedTask;
extern void n64rt_audio_run(const void *list, unsigned int bytes) __attribute__((weak));
/* A game build can act when a graphics task has been drawn, before its done
   events (Perfect Dark reads its depth buffer then). */
extern void n64rt_gfx_task_done(void) __attribute__((weak));
/* A game's own hook before a display task is drawn (Perfect Dark's checks). */
extern void n64rt_gfx_task_start(OSTask *task) __attribute__((weak));

void osSpTaskLoad(OSTask *task) { loadedTask = task; }

/* The last frame drawn was never copied out and the task now starts another
   (n64rt_gfx_frame_unshown): it is shown as a swap would show it. The task's
   thread holds plat_gfx_busy, so the retrace does not copy meanwhile. */
static void end_unshown_frame(void) {
    static unsigned int n;
    if (n++ < 5) plat_log("n64rt: two frames with no swap between, at retrace %u: the first ended first", statRetraces);
    n64rt_gfx_swap(0);
}

void osSpTaskStartGo(OSTask *task) {
    if (task == NULL) task = loadedTask;
    lastTaskStarted = task;
    tasksStarted++;
#ifdef N64RT_TRACE_TASKS
    {
        static int n;
#ifndef N64RT_TRACE_TASKS_FROM
#define N64RT_TRACE_TASKS_FROM 0
#endif
        if (statRetraces >= N64RT_TRACE_TASKS_FROM && n++ < 40)
            plat_log("TASK %p type %u data %p size %u  +40: %08x %08x", task, (unsigned)task->t.type,
                               task->t.data_ptr, (unsigned)task->t.data_size, ((u32 *)task)[16], ((u32 *)task)[17]);
    }
#endif
    if (task != NULL && task->t.type == M_GFXTASK) {
        /* A finished frame first (see osViSwapBuffer), without waiting for the
           GPU: a wait here would hold up the game's own thread. */
        copy_swapped_frame(0);
        statGfxTasks++;
        tasksSinceCopy++;
        n64rt_gfx_set_microcode(task_microcode(task));
        /* A test's fast-forward draws nothing, unless asked (plat_wii.c). */
        if (n64rt_fast_forward != 1) {
#ifndef N64RT_NO_FRAME_END /* debug: without it, to compare */
            n64rt_gfx_frame_unshown = end_unshown_frame;
#endif
            if (n64rt_gfx_task_start != NULL) n64rt_gfx_task_start(task);
            n64rt_gfx_run((Gfx *)task->t.data_ptr);
            if (n64rt_gfx_task_done != NULL) n64rt_gfx_task_done();
        }
        plat_gfx_busy = 0; /* set by copy_swapped_frame(0) */
        tasksFinished++;
        post_completion(OS_EVENT_SP);
        post_completion(OS_EVENT_DP);
    } else {
        /* Audio tasks: with audio_abi.c, the command list runs here as the
           audio microcode would; with audio_naudio.c the synthesizer is
           native code and there is nothing for a microcode to do. */
        if (task != NULL && task->t.type == M_AUDTASK && n64rt_audio_run != NULL)
            n64rt_audio_run(task->t.data_ptr, task->t.data_size);
        post_completion(OS_EVENT_SP);
    }
}

#ifdef N64RT_CPU_FRAMES
/* A picture the game made with the processor alone, straight in its frame
   buffer (16-bit), with no display task: the VI shows whatever is in that
   memory, the Wii only what its GPU drew. A game's build calls this wherever
   its code has finished painting (Donald Duck: Goin' Quackers writes the
   data cache back there: its notices, menus and loading screen, wii/ddgq). The
   buffer is drawn as a sheet of textures and shown like any other frame.
   Pieces of 62x30 pixels with a pixel more on each side, so that smoothing
   finds the neighbours' (64x32 of 16 bits is all of the texture memory).
   Two threads may paint at once: the second leaves its turn to the first. */
extern void n64rt_gfx_vi_size(int w, int h);
void n64rt_show_memory_frame(void *fb, int w, int h) {
    enum { PW = 62, PH = 30, MAX = 11 * 16 };
    static Gfx list[8 + MAX * 8];
    static volatile int painting, again;
    Gfx *d;
    int x, y;
    unsigned int lock = plat_lock();
    if (painting) {
        again = 1;
        plat_unlock(lock);
        return;
    }
    painting = 1;
    plat_unlock(lock);
    do {
        again = 0;
        n64rt_gfx_vi_size(w, h);
        n64rt_gfx_note_framebuffer(fb);
        d = list;
        /* (32-bit, so that the textures out of this memory are not taken for
           the picture being drawn: G_LOADTILE, gfx_f3dex2.c) */
        gDPSetColorImage(d++, G_IM_FMT_RGBA, G_IM_SIZ_32b, w, fb);
        gDPSetScissor(d++, G_SC_NON_INTERLACE, 0, 0, w, h);
        gDPSetOtherMode(d++, G_CYC_1CYCLE | G_TP_NONE | G_TD_CLAMP | G_TL_TILE | G_TT_NONE | G_TF_BILERP | G_TC_FILT | G_CK_NONE,
                        G_AC_NONE | G_ZS_PIXEL | G_RM_OPA_SURF | G_RM_OPA_SURF2);
        gDPSetCombineLERP(d++, 0, 0, 0, TEXEL0, 0, 0, 0, 1, 0, 0, 0, TEXEL0, 0, 0, 0, 1);
        for (y = 0; y < h; y += PH) {
            for (x = 0; x < w; x += PW) {
                int x0 = x > 0 ? x - 1 : 0, y0 = y > 0 ? y - 1 : 0;
                int x1 = x + PW < w ? x + PW : w - 1, y1 = y + PH < h ? y + PH : h - 1; /* the last pixel loaded */
                int ex = x + PW < w ? x + PW : w, ey = y + PH < h ? y + PH : h;
                if (d > list + 8 + (MAX - 1) * 8 - 2) break;
                gDPSetTextureImage(d++, G_IM_FMT_RGBA, G_IM_SIZ_16b, w, fb);
                gDPSetTile(d++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 16, 0, 0, 0, G_TX_CLAMP, 6, 0, G_TX_CLAMP, 6, 0);
                gDPLoadTile(d++, 0, x0 << 2, y0 << 2, x1 << 2, y1 << 2);
                gDPSetTileSize(d++, 0, x0 << 2, y0 << 2, x1 << 2, y1 << 2);
                gSPTextureRectangle(d++, x << 2, y << 2, ex << 2, ey << 2, 0, x << 5, y << 5, 1 << 10, 1 << 10);
            }
        }
        gSPEndDisplayList(d++);
        copy_swapped_frame(0);
        tasksSinceCopy++;
        n64rt_gfx_set_microcode(N64RT_UCODE_F3DEX2);
        if (n64rt_fast_forward != 1) n64rt_gfx_run(list);
        plat_gfx_busy = 0; /* set by copy_swapped_frame(0) */
        osViSwapBuffer(fb);
        lock = plat_lock();
        if (!again) painting = 0;
        plat_unlock(lock);
    } while (painting);
}
#endif

/* Tasks finish before anything could ask them to yield. */
void osSpTaskYield(void) {}
OSYieldResult osSpTaskYielded(OSTask *task) {
    (void)task;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Cartridge                                                            */
/* ------------------------------------------------------------------ */

static OSPiHandle cartHandle;

void osCreatePiManager(OSPri pri, OSMesgQueue *cmdQ, OSMesg *cmdBuf, s32 cmdMsgCnt) {
    (void)pri; (void)cmdQ; (void)cmdBuf; (void)cmdMsgCnt;
}
OSPiHandle *osCartRomInit(void) { return &cartHandle; }
OSPiHandle *osDriveRomInit(void) { return &cartHandle; }

static void rom_read(u32 devAddr, void *dst, u32 size) {
    devAddr &= 0x0FFFFFFF;
    statRomReads++;
    statRomBytes += size;
    if (devAddr > plat_rom_size || size > plat_rom_size - devAddr) {
        plat_fatal("n64rt: ROM read out of range: 0x%08x + 0x%x", (unsigned)devAddr, (unsigned)size);
    }
    memcpy(dst, plat_rom + devAddr, size);
#ifdef N64RT_ROM_TRACE
    /* Debug: big reads, with the retrace and the caller's caller. */
    if (size >= 16384)
        plat_log("ROMREAD retrace %u rom %06x size %u to %p from %p", statRetraces, (unsigned)devAddr, (unsigned)size,
                 dst, __builtin_return_address(1));
#endif
}

/* One 32-bit word from the cartridge bus. Past the end of the ROM there is
   nothing here: 0 (Pilotwings 64 looks for a development cartridge's marker
   at 0xFFB000). */
s32 osPiRawReadIo(u32 devAddr, u32 *data) {
    devAddr &= 0x0FFFFFFC;
    if (devAddr + 4 <= plat_rom_size) {
        const unsigned char *p = plat_rom + devAddr;
        *data = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
    } else {
        *data = 0;
    }
    return 0;
}
s32 osPiReadIo(u32 devAddr, u32 *data) { return osPiRawReadIo(devAddr, data); }

s32 osPiStartDma(OSIoMesg *mb, s32 pri, s32 direction, u32 devAddr, void *vAddr, u32 nbytes, OSMesgQueue *mq) {
    (void)pri;
    if (direction != OS_READ) return -1;
    rom_read(devAddr, vAddr, nbytes);
    if (mq != NULL) osSendMesg(mq, (OSMesg)mb, OS_MESG_NOBLOCK);
    return 0;
}

/* The raw PI call, for games that run their own DMA thread on the PI
   interrupt (Tony Hawk's Pro Skater): the copy is done at once and the
   OS_EVENT_PI message posted, as the interrupt would. */
s32 osPiRawStartDma(s32 direction, u32 devAddr, void *dramAddr, u32 size) {
    if (direction != OS_READ) return -1;
    rom_read(devAddr, dramAddr, size);
    post_event(OS_EVENT_PI);
    return 0;
}

s32 osEPiStartDma(OSPiHandle *handle, OSIoMesg *mb, s32 direction) {
    (void)handle;
    if (direction != OS_READ) return -1;
    rom_read(mb->devAddr, mb->dramAddr, mb->size);
    if (mb->hdr.retQueue != NULL) osSendMesg(mb->hdr.retQueue, (OSMesg)mb, OS_MESG_NOBLOCK);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Controllers                                                          */
/* ------------------------------------------------------------------ */

/* CONT_CARD_ON in a controller's status: a Controller Pak is plugged in.
   Only in builds with the runtime's pak (contpak.c, which defines
   n64rt_pak_flush); games that test this bit before osPfsInitPak
   (BattleTanx) need it. */
static u8 card_status(int channel) {
    return (n64rt_pak_flush != NULL && plat_pak_present(channel)) ? CONT_CARD_ON : 0;
}

s32 osContInit(OSMesgQueue *mq, u8 *bitpattern, OSContStatus *status) {
    PlatPad pads[4];
    int i;
    (void)mq;
    plat_read_pads(pads);
    *bitpattern = 0;
    for (i = 0; i < 4; i++) {
        status[i].type = CONT_TYPE_NORMAL;
        status[i].status = pads[i].connected ? card_status(i) : 0;
        status[i].errno = pads[i].connected ? 0 : CONT_NO_RESPONSE_ERROR;
        if (pads[i].connected) *bitpattern |= 1 << i;
    }
    plat_log("n64rt: controllers present at start: %x", *bitpattern);
    return 0;
}

/* How many controllers the game polls: all four are always read here. */
s32 osContSetCh(u8 n) { (void)n; return 0; }

/* Which controllers are plugged in, outside osContInit. */
static void cont_complete(OSMesgQueue *mq);
s32 osContStartQuery(OSMesgQueue *mq) {
    cont_complete(mq);
    return 0;
}
void osContGetQuery(OSContStatus *status) {
    PlatPad pads[4];
    int i;
    plat_read_pads(pads);
    for (i = 0; i < 4; i++) {
        status[i].type = CONT_TYPE_NORMAL;
        status[i].status = pads[i].connected ? card_status(i) : 0;
        status[i].errno = pads[i].connected ? 0 : CONT_NO_RESPONSE_ERROR;
    }
}

/* The read "completes" at once: a message to mq, then the SI event's.
   libultra's osContStartReadData waits on mq for its write's SI event and
   leaves only the read's event, so a game that has the SI event on mq gets
   one message there. N64RT_CONT_EVENT_ONLY does that (Elmo's Letter
   Adventure reads the controllers through its main queue and takes every
   message there for a pointer); the other games get both, as before. */
static void cont_complete(OSMesgQueue *mq) {
#ifdef N64RT_CONT_EVENT_ONLY
    if (mq != NULL && mq != events[OS_EVENT_SI].mq) osSendMesg(mq, (OSMesg)0, OS_MESG_NOBLOCK);
#else
    if (mq != NULL) osSendMesg(mq, (OSMesg)0, OS_MESG_NOBLOCK);
#endif
    post_event(OS_EVENT_SI);
}

s32 osContStartReadData(OSMesgQueue *mq) {
    cont_complete(mq);
    return 0;
}

void osContGetReadData(OSContPad *out) {
    PlatPad pads[4];
    int i;
#ifdef N64RT_TICK_ADDR
    n64rt_rand_state = *(volatile int *)N64RT_TICK_ADDR;
#endif
    plat_test_poll();
    plat_read_pads(pads);
    for (i = 0; i < 4; i++) {
        out[i].button = pads[i].connected ? pads[i].buttons : 0;
        out[i].stick_x = pads[i].connected ? pads[i].stick_x : 0;
        out[i].stick_y = pads[i].connected ? pads[i].stick_y : 0;
        out[i].errno = pads[i].connected ? 0 : CONT_NO_RESPONSE_ERROR;
    }
}

/* ------------------------------------------------------------------ */
/* Controller Pak and Rumble Pak: none plugged in                       */
/* ------------------------------------------------------------------ */

/* Weak: a game that saves to a Controller Pak links libultra's own pak code
   from its decomp, over contpak.c, instead. */

__attribute__((weak)) s32 osPfsInitPak(OSMesgQueue *mq, OSPfs *pfs, int channel) { (void)mq; (void)pfs; (void)channel; return PFS_ERR_NOPACK; }
__attribute__((weak)) s32 osPfsNumFiles(OSPfs *pfs, s32 *max, s32 *used) { (void)pfs; *max = 0; *used = 0; return PFS_ERR_NOPACK; }
__attribute__((weak)) s32 osPfsFreeBlocks(OSPfs *pfs, s32 *bytes) { (void)pfs; *bytes = 0; return PFS_ERR_NOPACK; }
__attribute__((weak)) s32 osPfsReadWriteFile(OSPfs *pfs, s32 file, u8 flag, int offset, int size, u8 *buf) {
    (void)pfs; (void)file; (void)flag; (void)offset; (void)size; (void)buf;
    return PFS_ERR_NOPACK;
}
__attribute__((weak)) s32 osPfsFindFile(OSPfs *pfs, u16 company, u32 game, u8 *name, u8 *ext, s32 *file) {
    (void)pfs; (void)company; (void)game; (void)name; (void)ext; (void)file;
    return PFS_ERR_NOPACK;
}
__attribute__((weak)) s32 osPfsDeleteFile(OSPfs *pfs, u16 company, u32 game, u8 *name, u8 *ext) {
    (void)pfs; (void)company; (void)game; (void)name; (void)ext;
    return PFS_ERR_NOPACK;
}
__attribute__((weak)) s32 osPfsFileState(OSPfs *pfs, s32 file, OSPfsState *state) { (void)pfs; (void)file; (void)state; return PFS_ERR_NOPACK; }
__attribute__((weak)) s32 osPfsAllocateFile(OSPfs *pfs, u16 company, u32 game, u8 *name, u8 *ext, int size, s32 *file) {
    (void)pfs; (void)company; (void)game; (void)name; (void)ext; (void)size; (void)file;
    return PFS_ERR_NOPACK;
}
/* The Rumble Pak: in the controllers the settings give one (plat_rumble_present);
   a Controller Pak in its place answers as libultra finds it there. */
s32 osMotorInit(OSMesgQueue *mq, OSPfs *pfs, int channel) {
    plat_rumble_used();
    if (!plat_rumble_present(channel))
        return n64rt_contpak_linked && plat_pak_present(channel) ? PFS_ERR_DEVICE : PFS_ERR_NOPACK;
    pfs->queue = mq;
    pfs->channel = channel;
    pfs->status = 0;
    pfs->activebank = 0x80;
    plat_rumble(channel, 0);
    return 0;
}
/* Older libultra's name for it (Perfect Dark). */
__attribute__((weak)) s32 osMotorProbe(OSMesgQueue *mq, OSPfs *pfs, s32 channel) {
    return osMotorInit(mq, pfs, channel);
}
/* MOTOR_START 1, MOTOR_STOP 0, MOTOR_STOP_HARD 2. */
s32 __osMotorAccess(OSPfs *pfs, s32 flag) {
    if (!plat_rumble_present(pfs->channel)) return PFS_ERR_NOPACK;
    plat_rumble(pfs->channel, flag == 1);
    return 0;
}
/* The same as functions, for libultra versions without the macros. */
#undef osMotorStart
#undef osMotorStop
#undef osMotorStopHard
__attribute__((weak)) s32 osMotorStart(OSPfs *pfs) { return __osMotorAccess(pfs, 1); }
__attribute__((weak)) s32 osMotorStop(OSPfs *pfs) { return __osMotorAccess(pfs, 0); }
__attribute__((weak)) s32 osMotorStopHard(OSPfs *pfs) { return __osMotorAccess(pfs, 2); }

/* ------------------------------------------------------------------ */
/* EEPROM (4 kbit: 64 blocks of 8 bytes; 16 kbit, 256 blocks, with
   N64RT_EEPROM_16K), kept in the platform's save file */
/* ------------------------------------------------------------------ */

#ifdef N64RT_EEPROM_16K
#define EEPROM_BYTES (EEP16K_MAXBLOCKS * EEPROM_BLOCK_SIZE)
#define EEPROM_TYPE EEPROM_TYPE_16K
#else
#define EEPROM_BYTES (EEPROM_MAXBLOCKS * EEPROM_BLOCK_SIZE)
#define EEPROM_TYPE EEPROM_TYPE_4K
#endif
static u8 eeprom[EEPROM_BYTES];
static int eepromLoaded;

static void eeprom_load(void) {
    if (!eepromLoaded) {
        unsigned int got = plat_save_load(eeprom, EEPROM_BYTES);
        eepromLoaded = 1;
        plat_log("n64rt: save file: %u bytes loaded", got);
    }
}

s32 osEepromProbe(OSMesgQueue *mq) { (void)mq; return EEPROM_TYPE; }

s32 osEepromLongRead(OSMesgQueue *mq, u8 address, u8 *buffer, int length) {
    u32 offset = (u32)address * EEPROM_BLOCK_SIZE;
    (void)mq;
    eeprom_load();
    if (length < 0 || offset + (u32)length > EEPROM_BYTES) return -1;
    memcpy(buffer, eeprom + offset, length);
    return 0;
}

s32 osEepromLongWrite(OSMesgQueue *mq, u8 address, u8 *buffer, int length) {
    u32 offset = (u32)address * EEPROM_BLOCK_SIZE;
    (void)mq;
    eeprom_load();
    if (length < 0 || offset + (u32)length > EEPROM_BYTES) return -1;
    memcpy(eeprom + offset, buffer, length);
    plat_save_store(eeprom, EEPROM_BYTES, offset, length);
    return 0;
}
s32 osEepromRead(OSMesgQueue *mq, u8 address, u8 *buffer) { return osEepromLongRead(mq, address, buffer, EEPROM_BLOCK_SIZE); }
s32 osEepromWrite(OSMesgQueue *mq, u8 address, u8 *buffer) { return osEepromLongWrite(mq, address, buffer, EEPROM_BLOCK_SIZE); }

/* ------------------------------------------------------------------ */
/* Small things                                                         */
/* ------------------------------------------------------------------ */

#ifdef osInitialize
/* libultra 2.0K and later: osInitialize() is a macro for this. */
void __osInitialize_common(void) {}
#else
void osInitialize(void) {}
#endif
u32 osGetCount(void) { return plat_count(); }

/* The OS clock: CPU count cycles since start-up or the last osSetTime(). */
static unsigned long long timeBase;
OSTime osGetTime(void) { return plat_time() - timeBase; }
void osSetTime(OSTime t) { timeBase = plat_time() - t; }

/* Timers. Games here start a one-shot timer and wait for its message straight
   away (a sleep), so the timer runs in the calling thread: it sleeps, then
   posts the message. A repeating timer would need a timer thread; none of the
   ported games uses one, so it is reported. */
int osSetTimer(OSTimer *t, OSTime countdown, OSTime interval, OSMesgQueue *mq, OSMesg msg) {
    static int warned;
    (void)t;
    if (interval != 0 && !warned) {
        warned = 1;
        plat_log("n64rt: repeating timer not supported (interval %u us), fired once",
                 (unsigned)OS_CYCLES_TO_USEC(interval));
    }
    if (countdown > 0) plat_sleep_us((unsigned int)OS_CYCLES_TO_USEC(countdown));
    if (mq != NULL) osSendMesg(mq, msg, OS_MESG_NOBLOCK);
    return 0;
}
/* The timer has already fired (see above). */
int osStopTimer(OSTimer *t) {
    (void)t;
    return 0;
}
void osInvalDCache(void *addr, s32 size) { (void)addr; (void)size; }
void osInvalICache(void *addr, s32 size) { (void)addr; (void)size; }
void osWritebackDCache(void *addr, s32 size) { (void)addr; (void)size; }
void osWritebackDCacheAll(void) {}
/* Games mask interrupts (osSetIntMask(OS_IM_NONE) ... osSetIntMask(old)) to
   change lists other threads use: with interrupts off no other thread can run
   in between. The game threads are platform threads here, switched on the
   platform's interrupts, so masking turns those off, as plat_lock does (the
   state is the calling thread's own, as on the N64). Goemon's scheduler
   threads add and remove retrace clients that way; when it did nothing, the
   swap thread could cut into the graphics thread's removal, the list lost the
   boot thread's client and the game stopped (Wii, 2026-12-07). Bit 0x400 is
   the CPU's interrupt line from the RCP (retrace, RSP, RDP, ...). */
OSIntMask osSetIntMask(OSIntMask mask) {
    unsigned int was = plat_lock();
    if (mask & 0x400) plat_unlock(PLAT_IRQS_ON);
    return was ? OS_IM_ALL : OS_IM_NONE;
}
/* Display lists and tasks carry ordinary pointers here; the display list
   interpreter resolves them. */
u32 osVirtualToPhysical(void *addr) { return (u32)addr; }

/* ------------------------------------------------------------------ */
/* Entry                                                                */
/* ------------------------------------------------------------------ */

/* The game's variables are placed at their N64 addresses (gen_layout.py).
   Initialised ones were loaded with the program; the rest of the N64 RAM is
   cleared here (zero data, variables known only by address, the game's heap
   and frame buffers), as Dolphin has it: a real Wii's RAM holds what the
   launcher left. */
extern const unsigned int n64rt_bss_runs[][2];
void n64rt_prepare_memory(void) {
    int i;
    for (i = 0; n64rt_bss_runs[i][0] != 0; i++) {
        bzero((void *)n64rt_bss_runs[i][0], n64rt_bss_runs[i][1] - n64rt_bss_runs[i][0]);
    }
}

void n64rt_game_main(void) {
    /* The thread the boot code runs on is a thread like any other to the game
       (it typically turns itself into the idle thread). */
    static OSThread bootThread;
    threads[0].os = &bootThread;
    threads[0].plat = plat_thread_self();
    bootThread.priority = 127;
    plat_thread_set_prio(threads[0].plat, map_pri(bootThread.priority));
    plat_log("n64rt: starting game entry (libultra layer)");
    N64RT_GAME_ENTRY(NULL);
    /* Boot code that only starts the first real thread returns here (on the
       N64 it is never resumed): park for good. */
    threads[0].stopped = 1;
    for (;;) plat_thread_stop_self();
}
