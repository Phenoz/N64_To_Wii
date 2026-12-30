/* What the N64's audio interface answers when a game asks how much is left to
   play (osAiGetLength). Included by the two sound libraries, audio_naudio.c
   and audio_abi.c, which queue the game's buffers in a ring.

   The N64 plays a buffer sample by sample and holds a second one behind it;
   its length register counts what is left of the first alone. Games size
   their next buffer by it (frame size - left + a few samples more), so the
   answer has to be the same: with the waiting buffer counted in, they made
   their shortest buffer every time and the sound ran short.

   The Wii's output takes 512 samples (16 ms) at a time from the ring, for the
   16 ms that follow. In between, the samples it will take next count as
   played one by one, as the N64 would have. So whenever it takes a block, the
   N64 would have played those very samples already: they are there.

   One thing is not as on the N64. A game that finds the queue empty (after a
   load) as it adds its shortest buffer is told of one whole buffer waiting,
   makes its shortest again, and so on: a gap in every frame, 2% of the sound.
   On the N64 the next small delay of its threads ended that; here they keep
   time too well, and one game stayed in it for 16 seconds. So a buffer that
   came too late counts as nothing left, and the next one is a long one. */
#ifndef N64RT_AI_FIFO_H
#define N64RT_AI_FIFO_H
#include "plat.h"

#define AI_BLOCK_US 16000u /* 512 samples at 32 kHz */
static volatile unsigned int aiTaken;  /* when the output last took a block */
static unsigned int aiQueued;          /* length of the buffer queued last */
static int aiLate;                     /* it came when nothing was left */

/* Of the samples in the ring, those the N64 would have played by now. */
static unsigned int ai_played(unsigned int hz) {
    unsigned int us = plat_time_us() - aiTaken;
    if (us > AI_BLOCK_US) us = AI_BLOCK_US;
    return us * (hz / 25u) / 40000u; /* (us * hz / 1,000,000 in 32 bits) */
}

/* A reserve the game is not told of, in samples: none at first, 8 ms more each
   time the sound runs out while the game plays, 40 at most. Loading holds the
   Wii's threads up for longer than the N64's; a game that keeps as little as
   6 ms in hand (Hot Wheels) then had a gap in every load. The others go
   without, and are heard no later for it. */
static unsigned int aiReserve, aiBuffers, aiQueuedAt;
static volatile int aiDry; /* the output ran out in the middle of a block */

/* The game queues a buffer; fill: samples in the ring before it, hz: the
   game's rate. */
static void ai_queue(unsigned int frames, unsigned int fill, unsigned int hz) {
    unsigned int now = plat_time_us();
    aiLate = fill <= ai_played(hz);
    /* (not as the game starts, nor when it had stopped its sound itself) */
    if (aiDry && aiBuffers > 120 && now - aiQueuedAt < 250000u && aiReserve < hz / 25u) aiReserve += hz / 125u;
    aiDry = 0;
    aiBuffers++;
    aiQueuedAt = now;
    aiQueued = frames;
}

/* What the length register would say, in samples. */
static unsigned int ai_left(unsigned int fill, unsigned int hz) {
    unsigned int played = ai_played(hz);
    if (aiLate || fill <= played) return 0;
    fill -= played;
    if (fill <= aiReserve) return 0;
    fill -= aiReserve;
    return fill > aiQueued ? fill - aiQueued : fill;
}

/* Whether the interface holds two buffers, the one playing and one behind it
   (AI_STATUS_FIFO_FULL). A game may make its buffers longer than a retrace and
   skip one when it is told so: never told, both Elmo games mixed one and a
   half times too much, their music ran that much too fast, a third of it was
   thrown away and the rest came 0.37 s late.

   The last 8 ms of the playing buffer do not count: a game that waits another
   retrace for them is left with too little for the Wii's threads. */
static int ai_full(unsigned int fill, unsigned int hz) {
    return !aiLate && fill > ai_played(hz) + aiQueued + aiReserve + hz / 125u;
}

/* For the log: how long the game's sound waits here before it is heard, and
   the buffers there was no room for, since the last call. */
static unsigned int aiWaitSum, aiWaitCount, aiDropped;
static unsigned int n64rt_audio_queue(unsigned int hz, unsigned int *dropped) {
    unsigned int ms = aiWaitCount ? (unsigned int)((unsigned long long)aiWaitSum * 1000 / aiWaitCount / hz) : 0;
    *dropped = aiDropped;
    aiWaitSum = aiWaitCount = aiDropped = 0;
    return ms;
}
#endif
