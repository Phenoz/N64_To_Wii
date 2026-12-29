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

/* The game queues a buffer; fill: samples in the ring before it, hz: the
   game's rate. */
static void ai_queue(unsigned int frames, unsigned int fill, unsigned int hz) {
    aiLate = fill <= ai_played(hz);
    aiQueued = frames;
}

/* What the length register would say, in samples. */
static unsigned int ai_left(unsigned int fill, unsigned int hz) {
    unsigned int played = ai_played(hz);
    if (aiLate || fill <= played) return 0;
    fill -= played;
    return fill > aiQueued ? fill - aiQueued : fill;
}
#endif
