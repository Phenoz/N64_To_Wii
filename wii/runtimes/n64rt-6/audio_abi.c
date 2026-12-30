/*
 * n64rt audio, the microcode way: the game's own synthesizer (libultra's
 * n_audio, built from the decomp) writes audio command lists, and this file
 * runs them on the CPU as the RSP's audio microcode would, into a 4 KB copy
 * of its data memory (DMEM). The result is saved back to N64 RAM, the game
 * hands it to the audio interface (osAiSetNextBuffer), and it plays from a
 * ring at the Wii's 32 kHz.
 *
 * Use this file instead of audio_naudio.c (which replaces the synthesizer
 * itself) for games whose synthesizer is part of the decomp and has its own
 * additions (Perfect Dark's n_audio: Rare's filters and MP3).
 *
 * The command semantics (n_audio's ABI: fixed buffers of 184 samples, an
 * envelope mixer with a linear ramp) and the ADPCM, resampling and mixing
 * arithmetic follow the mixer of the Perfect Dark PC port
 * (github.com/fgsfdsfgs/perfect_dark, port/src/mixer.c, MIT licence), its
 * scalar code paths, on a big-endian host.
 */
#include <ultra64.h>
#include <string.h>
#include "plat.h"

/* n_audio's buffers (n_synthInternals.h): 184 samples, 368 bytes. */
#define NUM_SAMPLES 184
#define NUM_BYTES 368
#define OFS_BASE 0
#define OFS_MAIN_L 1248
#define OFS_MAIN_R 1616
#define OFS_AUX_L 1984
#define OFS_AUX_R 2352

#define ROUND_UP_32(v) (((v) + 31) & ~31)
#define ROUND_UP_16(v) (((v) + 15) & ~15)
#define ROUND_UP_8(v) (((v) + 7) & ~7)

#define DMEM_SIZE 4096

typedef short AdpcmState[16];
typedef short ResampleState[16];

static struct {
    short vol[2];
    short target[2];
    int rate[2];
    short volDry, volWet;
    short *adpcmLoopState;
    short adpcmTable[8][2][8];
    short guard[32]; /* the resampler reads a little before its input */
    union {
        short s16[DMEM_SIZE / 2 + 64];
        unsigned char u8[DMEM_SIZE + 128];
    } buf;
} rspa;

#define BUF_U8(a) (rspa.buf.u8 + ((a) & (DMEM_SIZE - 1)))
#define BUF_S16(a) ((short *)BUF_U8((a) & ~1))

/* RDRAM addresses in the command list are physical (osVirtualToPhysical),
   which the runtime leaves as the pointers they were; segment 0 only. */
static void *dram(unsigned int a) {
    return (void *)(a | 0x80000000u);
}

static const short resampleTable[64][4] = {
    {0x0c39, 0x66ad, 0x0d46, (short)0xffdf}, {0x0b39, 0x6696, 0x0e5f, (short)0xffd8},
    {0x0a44, 0x6669, 0x0f83, (short)0xffd0}, {0x095a, 0x6626, 0x10b4, (short)0xffc8},
    {0x087d, 0x65cd, 0x11f0, (short)0xffbf}, {0x07ab, 0x655e, 0x1338, (short)0xffb6},
    {0x06e4, 0x64d9, 0x148c, (short)0xffac}, {0x0628, 0x643f, 0x15eb, (short)0xffa1},
    {0x0577, 0x638f, 0x1756, (short)0xff96}, {0x04d1, 0x62cb, 0x18cb, (short)0xff8a},
    {0x0435, 0x61f3, 0x1a4c, (short)0xff7e}, {0x03a4, 0x6106, 0x1bd7, (short)0xff71},
    {0x031c, 0x6007, 0x1d6c, (short)0xff64}, {0x029f, 0x5ef5, 0x1f0b, (short)0xff56},
    {0x022a, 0x5dd0, 0x20b3, (short)0xff48}, {0x01be, 0x5c9a, 0x2264, (short)0xff3a},
    {0x015b, 0x5b53, 0x241e, (short)0xff2c}, {0x0101, 0x59fc, 0x25e0, (short)0xff1e},
    {0x00ae, 0x5896, 0x27a9, (short)0xff10}, {0x0063, 0x5720, 0x297a, (short)0xff02},
    {0x001f, 0x559d, 0x2b50, (short)0xfef4}, {(short)0xffe2, 0x540d, 0x2d2c, (short)0xfee8},
    {(short)0xffac, 0x5270, 0x2f0d, (short)0xfedb}, {(short)0xff7c, 0x50c7, 0x30f3, (short)0xfed0},
    {(short)0xff53, 0x4f14, 0x32dc, (short)0xfec6}, {(short)0xff2e, 0x4d57, 0x34c8, (short)0xfebd},
    {(short)0xff0f, 0x4b91, 0x36b6, (short)0xfeb6}, {(short)0xfef5, 0x49c2, 0x38a5, (short)0xfeb0},
    {(short)0xfedf, 0x47ed, 0x3a95, (short)0xfeac}, {(short)0xfece, 0x4611, 0x3c85, (short)0xfeab},
    {(short)0xfec0, 0x4430, 0x3e74, (short)0xfeac}, {(short)0xfeb6, 0x424a, 0x4060, (short)0xfeaf},
    {(short)0xfeaf, 0x4060, 0x424a, (short)0xfeb6}, {(short)0xfeac, 0x3e74, 0x4430, (short)0xfec0},
    {(short)0xfeab, 0x3c85, 0x4611, (short)0xfece}, {(short)0xfeac, 0x3a95, 0x47ed, (short)0xfedf},
    {(short)0xfeb0, 0x38a5, 0x49c2, (short)0xfef5}, {(short)0xfeb6, 0x36b6, 0x4b91, (short)0xff0f},
    {(short)0xfebd, 0x34c8, 0x4d57, (short)0xff2e}, {(short)0xfec6, 0x32dc, 0x4f14, (short)0xff53},
    {(short)0xfed0, 0x30f3, 0x50c7, (short)0xff7c}, {(short)0xfedb, 0x2f0d, 0x5270, (short)0xffac},
    {(short)0xfee8, 0x2d2c, 0x540d, (short)0xffe2}, {(short)0xfef4, 0x2b50, 0x559d, 0x001f},
    {(short)0xff02, 0x297a, 0x5720, 0x0063}, {(short)0xff10, 0x27a9, 0x5896, 0x00ae},
    {(short)0xff1e, 0x25e0, 0x59fc, 0x0101}, {(short)0xff2c, 0x241e, 0x5b53, 0x015b},
    {(short)0xff3a, 0x2264, 0x5c9a, 0x01be}, {(short)0xff48, 0x20b3, 0x5dd0, 0x022a},
    {(short)0xff56, 0x1f0b, 0x5ef5, 0x029f}, {(short)0xff64, 0x1d6c, 0x6007, 0x031c},
    {(short)0xff71, 0x1bd7, 0x6106, 0x03a4}, {(short)0xff7e, 0x1a4c, 0x61f3, 0x0435},
    {(short)0xff8a, 0x18cb, 0x62cb, 0x04d1}, {(short)0xff96, 0x1756, 0x638f, 0x0577},
    {(short)0xffa1, 0x15eb, 0x643f, 0x0628}, {(short)0xffac, 0x148c, 0x64d9, 0x06e4},
    {(short)0xffb6, 0x1338, 0x655e, 0x07ab}, {(short)0xffbf, 0x11f0, 0x65cd, 0x087d},
    {(short)0xffc8, 0x10b4, 0x6626, 0x095a}, {(short)0xffd0, 0x0f83, 0x6669, 0x0a44},
    {(short)0xffd8, 0x0e5f, 0x6696, 0x0b39}, {(short)0xffdf, 0x0d46, 0x66ad, 0x0c39},
};

static short clamp16(int v) {
    if (v < -0x8000) return -0x8000;
    if (v > 0x7fff) return 0x7fff;
    return (short)v;
}

/* ------------------------------------------------------------------ */
/* Commands                                                             */
/* ------------------------------------------------------------------ */

static void adpcm_dec(int flags, short *state, int nbytes, int inofs, int outofs) {
    unsigned char *in = BUF_U8(inofs);
    short *out = BUF_S16(outofs);
    nbytes = ROUND_UP_32(nbytes);
    if ((outofs & (DMEM_SIZE - 1)) + 32 + nbytes > DMEM_SIZE) nbytes = DMEM_SIZE - 32 - (outofs & (DMEM_SIZE - 1));
    if (flags & A_INIT) {
        memset(out, 0, 16 * sizeof(short));
    } else if (flags & A_LOOP) {
        if (rspa.adpcmLoopState) memcpy(out, rspa.adpcmLoopState, 16 * sizeof(short));
    } else {
        memcpy(out, state, 16 * sizeof(short));
    }
    out += 16;
    while (nbytes > 0) {
        int shift = *in >> 4, i;
        short (*tbl)[8] = rspa.adpcmTable[*in++ & 7];
        for (i = 0; i < 2; i++) {
            short ins[8], prev1 = out[-1], prev2 = out[-2];
            int j, k;
            for (j = 0; j < 4; j++) {
                ins[j * 2] = (short)((((int)(*in >> 4) << 28) >> 28) << shift);
                ins[j * 2 + 1] = (short)((((int)(*in++ & 0xf) << 28) >> 28) << shift);
            }
            for (j = 0; j < 8; j++) {
                int acc = tbl[0][j] * prev2 + tbl[1][j] * prev1 + (ins[j] << 11);
                for (k = 0; k < j; k++) acc += tbl[1][(j - k) - 1] * ins[k];
                acc >>= 11;
                *out++ = clamp16(acc);
            }
        }
        nbytes -= 16 * sizeof(short);
    }
    memcpy(state, out - 16, 16 * sizeof(short));
}

static void resample(int flags, unsigned int pitch, short *state, int inofs, int outflag) {
    short tmp[16];
    short *inInitial = BUF_S16(inofs), *in = inInitial;
    short *out = BUF_S16(OFS_BASE + ((outflag & 3) != 0) * NUM_BYTES);
    int nbytes = ROUND_UP_16(NUM_BYTES), i;
    unsigned int acc;
    if (flags & A_INIT) {
        memset(tmp, 0, sizeof(tmp));
    } else {
        memcpy(tmp, state, sizeof(tmp));
    }
    if (flags & 2) {
        memcpy(in - 8, tmp + 8, 8 * sizeof(short));
        /* tmp[5] is -8..-15 (bytes) as resample() saves it; anything else is
           not a state this code wrote. */
        if (tmp[5] <= 0 && tmp[5] >= -16) in -= tmp[5] / (int)sizeof(short);
    }
    in -= 4;
    if (in < rspa.guard || in > rspa.buf.s16 + DMEM_SIZE / 2 - NUM_SAMPLES * 4) {
        static int warned;
        if (!warned) {
            warned = 1;
            plat_log("n64rt audio: resample input %d outside DMEM", (int)(in - rspa.buf.s16));
        }
        return;
    }
    acc = (unsigned short)tmp[4];
    memcpy(in, tmp, 4 * sizeof(short));
    do {
        for (i = 0; i < 8; i++) {
            const short *t = resampleTable[acc * 64 >> 16];
            int s = ((in[0] * t[0] + 0x4000) >> 15) + ((in[1] * t[1] + 0x4000) >> 15) +
                    ((in[2] * t[2] + 0x4000) >> 15) + ((in[3] * t[3] + 0x4000) >> 15);
            *out++ = clamp16(s);
            acc += pitch << 1;
            in += acc >> 16;
            acc &= 0xFFFF;
        }
        nbytes -= 8 * sizeof(short);
    } while (nbytes > 0);
    state[4] = (short)acc;
    memcpy(state, in, 4 * sizeof(short));
    i = (int)(in - inInitial + 4) & 7;
    in -= i;
    if (i != 0) i = -8 - i;
    state[5] = (short)i;
    memcpy(state + 8, in, 8 * sizeof(short));
}

/* The envelope state as the microcode keeps it in RDRAM between frames (its
   own layout: only this code reads it). */
typedef struct {
    int t[2];
    int rate[2];
    short tgt[2];
    short volDry, volWet;
} EnvState;

static void env_mixer(int flags, EnvState *saved, short rvol) {
    short *in = BUF_S16(OFS_BASE);
    short *dry[2] = { BUF_S16(OFS_MAIN_L), BUF_S16(OFS_MAIN_R) };
    short *wet[2] = { BUF_S16(OFS_AUX_L), BUF_S16(OFS_AUX_R) };
    int t[2], tgt[2], rate[2], i, j;
    short volDry, volWet;

    rspa.vol[1] = rvol;
    if (flags & A_INIT) {
        for (i = 0; i < 2; i++) {
            t[i] = rspa.vol[i] << 16;
            rate[i] = rspa.rate[i] >> 3;
            tgt[i] = rspa.target[i] << 16;
        }
        volDry = rspa.volDry;
        volWet = rspa.volWet;
    } else {
        for (i = 0; i < 2; i++) {
            t[i] = saved->t[i];
            rate[i] = saved->rate[i];
            tgt[i] = saved->tgt[i] << 16;
        }
        volDry = saved->volDry;
        volWet = saved->volWet;
    }
    for (i = 0; i < NUM_SAMPLES; i++) {
        short vol[2], gain[4], s = in[i];
        for (j = 0; j < 2; j++) {
            t[j] += rate[j];
            if ((rate[j] <= 0 && t[j] <= tgt[j]) || (rate[j] > 0 && t[j] >= tgt[j])) {
                t[j] = tgt[j];
                rate[j] = 0;
            }
            vol[j] = (short)(t[j] >> 16);
        }
        gain[0] = clamp16((vol[0] * volDry + 0x4000) >> 15);
        gain[1] = clamp16((vol[1] * volDry + 0x4000) >> 15);
        gain[2] = clamp16((vol[0] * volWet + 0x4000) >> 15);
        gain[3] = clamp16((vol[1] * volWet + 0x4000) >> 15);
        dry[0][i] = clamp16(dry[0][i] + ((s * gain[0]) >> 15));
        dry[1][i] = clamp16(dry[1][i] + ((s * gain[1]) >> 15));
        wet[0][i] = clamp16(wet[0][i] + ((s * gain[2]) >> 15));
        wet[1][i] = clamp16(wet[1][i] + ((s * gain[3]) >> 15));
    }
    for (i = 0; i < 2; i++) {
        saved->t[i] = t[i];
        saved->rate[i] = rate[i];
        saved->tgt[i] = (short)(tgt[i] >> 16);
    }
    saved->volDry = volDry;
    saved->volWet = volWet;
}

static void mix(short gain, int inAddr, int outAddr) {
    int nbytes = ROUND_UP_16(NUM_BYTES), i;
    short *in = BUF_S16(inAddr), *out = BUF_S16(outAddr);
    if (gain == -0x8000) {
        for (i = 0; i < nbytes / 2; i++) out[i] = clamp16(out[i] - in[i]);
        return;
    }
    for (i = 0; i < nbytes / 2; i++) out[i] = clamp16((out[i] * 0x7fff + in[i] * gain + 0x4000) >> 15);
}

static void set_volume(int flags, short v, short t, short r) {
    if (flags & A_VOL) {
        if (flags & A_LEFT) {
            rspa.vol[0] = v;
            rspa.volDry = t;
            rspa.volWet = r;
        } else {
            rspa.target[1] = v;
            rspa.rate[1] = (int)((unsigned short)t << 16 | (unsigned short)r);
        }
    } else { /* A_RATE */
        rspa.target[0] = v;
        rspa.rate[0] = (int)((unsigned short)t << 16 | (unsigned short)r);
    }
}

static void interleave(void) {
    const short *l = BUF_S16(OFS_MAIN_L), *r = BUF_S16(OFS_MAIN_R);
    short tmp[NUM_SAMPLES * 2];
    int i;
    for (i = 0; i < NUM_SAMPLES; i++) {
        tmp[i * 2] = l[i];
        tmp[i * 2 + 1] = r[i];
    }
    memcpy(BUF_S16(OFS_BASE), tmp, sizeof(tmp));
}

/* A length that stays inside DMEM from a DMEM address (the microcode's
   DMA engine would wrap or stop; overrunning our copy must not happen). */
static unsigned int dmem_len(unsigned int addr, unsigned int len) {
    addr &= DMEM_SIZE - 1;
    return addr + len > DMEM_SIZE ? DMEM_SIZE - addr : len;
}

/* Commands this file does not do (yet), each reported once. */
static void unhandled(unsigned int op, unsigned int w0, unsigned int w1) {
    static unsigned char seen[256];
    if (!seen[op & 0xFF]) {
        seen[op & 0xFF] = 1;
        plat_log("n64rt audio: command 0x%02x not done (w0 %08x w1 %08x)", op, w0, w1);
    }
}

/* A game can handle commands of its own (Perfect Dark's MP3 commands). */
extern int n64rt_audio_game_command(unsigned int w0, unsigned int w1, unsigned char *dmem) __attribute__((weak));

void n64rt_audio_run(const void *list, unsigned int bytes) {
    const Acmd *cmd = (const Acmd *)list;
    const Acmd *end = (const Acmd *)((const unsigned char *)cmd + bytes);
#ifdef N64RT_AUDIO_SKIP_LISTS
    return; /* debug: audio command lists not run */
#endif
    for (; cmd < end; cmd++) {
        unsigned int w0 = cmd->words.w0, w1 = cmd->words.w1, op = w0 >> 24;
        if (n64rt_audio_game_command != NULL && n64rt_audio_game_command(w0, w1, rspa.buf.u8)) continue;
        switch (op) {
            case A_SPNOOP:
                break;
            case A_ADPCM:
                adpcm_dec(w1 >> 28, (short *)dram(w0 & 0xFFFFFF), (w1 >> 16) & 0xFFF, (w1 >> 12) & 0xF, w1 & 0xFFF);
                break;
            case A_CLEARBUFF:
                memset(BUF_U8(w0 & 0xFFFF), 0, dmem_len(w0 & 0xFFFF, ROUND_UP_16(w1 & 0xFFFF)));
                break;
            case A_ENVMIXER:
                env_mixer((w0 >> 16) & 0xFF, (EnvState *)dram(w1), (short)(w0 & 0xFFFF));
                break;
            case A_LOADBUFF:
                memcpy(BUF_U8(w0 & 0xFFF), dram(w1), dmem_len(w0 & 0xFFF, ROUND_UP_8((w0 >> 12) & 0xFFF)));
                break;
            case A_RESAMPLE:
                resample(w1 >> 30, (w1 >> 14) & 0xFFFF, (short *)dram(w0 & 0xFFFFFF), (w1 >> 2) & 0xFFF, w1 & 3);
                break;
            case A_SAVEBUFF:
                memcpy(dram(w1), BUF_U8(w0 & 0xFFF), dmem_len(w0 & 0xFFF, ROUND_UP_8((w0 >> 12) & 0xFFF)));
                break;
            case A_SETVOL:
                set_volume((w0 >> 16) & 0xFF, (short)(w0 & 0xFFFF), (short)(w1 >> 16), (short)(w1 & 0xFFFF));
                break;
            case A_DMEMMOVE:
                {
                unsigned int n = dmem_len(w1 >> 16, dmem_len(w0 & 0xFFFF, ROUND_UP_16(w1 & 0xFFFF)));
                memmove(BUF_U8(w1 >> 16), BUF_U8(w0 & 0xFFFF), n);
            }
                break;
            case A_LOADADPCM: {
                unsigned int n = w0 & 0xFFFFFF;
                if (n > sizeof(rspa.adpcmTable)) n = sizeof(rspa.adpcmTable);
                memcpy(rspa.adpcmTable, dram(w1), n);
                break;
            }
            case A_MIXER:
                mix((short)(w0 & 0xFFFF), w1 >> 16, w1 & 0xFFFF);
                break;
            case A_INTERLEAVE:
                interleave();
                break;
            case A_SETLOOP:
                rspa.adpcmLoopState = (short *)dram(w1);
                break;
            default: /* A_POLEF and anything else */
                unhandled(op, w0, w1);
                break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Audio interface                                                      */
/* ------------------------------------------------------------------ */

#define RING_FRAMES 8192 /* stereo frames; a power of two */
static short ring[RING_FRAMES * 2];
static volatile unsigned int ringHead, ringTail;
static unsigned int ringFrac;
#include "ai_fifo.h"
static short lastOut[2];
static unsigned int aiRate = 22050;

static unsigned int ring_fill(void) {
    return (ringHead - ringTail) & (RING_FRAMES - 1);
}

u32 osAiGetLength(void) {
    unsigned int taken, left;
    do { /* (the output's thread can come in between) */
        taken = aiTaken;
        left = ai_left(ring_fill(), aiRate);
    } while (taken != aiTaken);
    return left * 4;
}
/* The AI's FIFO holds two buffers: full while one waits behind the one that
   plays, DMA busy while anything is (one game's sound code queues
   a buffer whenever the FIFO is not full; when this always said ready, it
   mixed many times faster than the sound played and most buffers were
   refused as busy: no sound). */
u32 osAiGetStatus(void) {
    unsigned int taken, status;
    do { /* (the output's thread can come in between) */
        unsigned int fill = ring_fill();
        taken = aiTaken;
        status = 0;
        if (fill > ai_played(aiRate)) status |= 1u << 30; /* AI_STATUS_DMA_BUSY */
        if (ai_full(fill, aiRate)) status |= 1u << 31;    /* AI_STATUS_FIFO_FULL */
    } while (taken != aiTaken);
    return status;
}
s32 osAiSetFrequency(u32 hz) {
    if (hz >= 8000 && hz <= 48000) aiRate = hz;
    return (s32)hz;
}
s32 osAiSetNextBuffer(void *buf, u32 bytes) {
    const short *src = (const short *)buf;
    unsigned int frames = bytes / 4, i;
    if (frames > RING_FRAMES - 1 - ring_fill()) { /* interface busy */
        aiDropped++;
        return -1;
    }
    for (i = 0; i < frames; i++) {
        unsigned int w = (ringHead + i) & (RING_FRAMES - 1);
        ring[w * 2] = src[i * 2];
        ring[w * 2 + 1] = src[i * 2 + 1];
    }
    ai_queue(frames, ring_fill(), aiRate);
    ringHead = (ringHead + frames) & (RING_FRAMES - 1);
    return 0;
}

/* How often the ring ran dry in the middle of a block since the last call, and
   for how many samples of the output (gaps in the sound; for the log). As in
   audio_naudio.c. */
static unsigned int ringGaps, ringGapSamples;
unsigned int n64rt_audio_gaps(unsigned int *samples, unsigned int *wait, unsigned int *dropped) {
    unsigned int n = ringGaps;
    *wait = n64rt_audio_queue(aiRate, dropped);
    *samples = ringGapSamples;
    ringGaps = ringGapSamples = 0;
    return n;
}

/* Platform audio output: 32 kHz stereo, pulled from the ring. */
void n64rt_audio_render(short *out, int frames) {
    int playing = ring_fill() >= 2;
    aiTaken = plat_time_us();
    aiWaitSum += ring_fill();
    aiWaitCount++;
    unsigned int step = (unsigned int)(((unsigned long long)aiRate << 16) / 32000);
    int i;
    for (i = 0; i < frames; i++) {
        if (ring_fill() >= 2) {
            unsigned int t = ringTail, n = (t + 1) & (RING_FRAMES - 1);
            int f = (int)(ringFrac >> 1);
            lastOut[0] = (short)(ring[t * 2] + (((ring[n * 2] - ring[t * 2]) * f) >> 15));
            lastOut[1] = (short)(ring[t * 2 + 1] + (((ring[n * 2 + 1] - ring[t * 2 + 1]) * f) >> 15));
            ringFrac += step;
            ringTail = (t + (ringFrac >> 16)) & (RING_FRAMES - 1);
            ringFrac &= 0xFFFF;
        } else {
            if (playing) {
                ringGaps++, aiDry = 1;
                ringGapSamples += frames - i;
                playing = 0;
            }
            lastOut[0] -= lastOut[0] / 16;
            lastOut[1] -= lastOut[1] / 16;
        }
        out[i * 2] = lastOut[0];
        out[i * 2 + 1] = lastOut[1];
    }
}

int n64rt_audio_active_voices(void) {
    return 0;
}
