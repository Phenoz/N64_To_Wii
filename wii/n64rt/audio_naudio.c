/*
 * Software replacement for the N64 audio synthesizer (libultra n_audio).
 *
 * The game's music driver (libmus) is compiled unchanged; it talks to the
 * synthesizer through the n_alSyn* voice API. On N64 those calls end up as
 * command lists for the RSP audio microcode. Here they drive a small C mixer
 * instead: VADPCM / raw 16-bit sample decoding straight from the ROM image,
 * pitch resampling, volume ramps, panning and a reverb send.
 *
 * Volume, pan and effect curves follow n_env.c so loudness matches.
 *
 * This file is compiled against the N64 headers. The platform pulls audio
 * with n64rt_audio_render().
 */
#include <ultra64.h>
#ifdef N64RT_AUDIO_CLASSIC
/* Classic audio library (alSyn*, alAudioFrame): the game runs its own audio
   thread, which asks for a frame of samples each retrace and queues it on the
   audio interface. See the classic section at the end of this file. */
#include <libaudio.h>
typedef ALVoice N_ALVoice;
#else
#include <n_libaudio_sc.h>
#include <n_libaudio_sn_sc.h>
#include <nusys.h>
#include <nualstl_n.h>
#endif

#include "plat.h"

#define MAX_VOICES 64
/* How many the game has (its ALSynConfig's maxPVoices): 16 to 48. */
static int voiceLimit = 32;
#define CHUNK 256
#define FRAC_ONE 0x10000

/* Sample rate the synthesizer runs at. Sample pitches and the music driver's
   callback period are relative to it. */
static int synthRate = 32000;

#ifndef N64RT_AUDIO_CLASSIC
/* ------------------------------------------------------------------ */
/* NuSystem audio globals the game and libmus expect                    */
/* ------------------------------------------------------------------ */

u32 nuAuFrameCounter = 0;
ALHeap nuAuHeap;
NUAuSeqPlayer nuAuSeqPlayer[4];
ALBankFile *nuAuSeqBank_ptr;
ALBankFile *nuAuSndBank_ptr = NULL;
ALSndId *nuAuSndId = NULL;
u8 nuAuTaskStop = 1;
u8 nuAuPreNMI = 0;
NUAuPreNMIFunc nuAuPreNMIFunc = NULL;

/* No RSP reading sample pointers behind the CPU's back, no interrupt masking. */
void osWritebackDCacheAll(void) {}
OSIntMask osSetIntMask(OSIntMask mask) { return mask; }

void nuAuPreNMIProc(NUScMsg mesg_type, u32 frameCounter) {
    (void)mesg_type;
    (void)frameCounter;
}
#endif

/* ------------------------------------------------------------------ */
/* Voices                                                               */
/* ------------------------------------------------------------------ */

typedef struct {
    int allocated;
    int playing;
    N_ALVoice *owner;
    unsigned int serial; /* when it was given out */
    int taken;           /* taken over from another sound: not taken again */
    int dying;           /* what that sound still plays, fading out */

    /* sample source */
    const u8 *data;
    int adpcm;
    const s16 *book;
    int order;
    int npredictors;
    u32 total; /* samples in the wave */
    u32 loopStart, loopEnd, loopCount;
    const s16 *loopState;

    /* decoder state */
    u32 pos; /* index of the next sample to produce */
    u32 nextFrame;
    int decIdx;
    s16 dec[16];
    int ended;
#ifdef N64RT_STREAM_NEXT
    int streaming, streamLeft;
    const s16 *stream;
#endif

    /* resampler */
    s32 s0, s1;
    u32 frac;
    u32 step;

    /* envelope */
    s32 volume; /* after the loudness curve, 0..32767 */
    int pan;    /* 0..127 */
    int fxMix;  /* 0..127 */
    float curL, curR, incL, incR;
    float tgtL, tgtR;
    int rampLeft;
} Voice;

static Voice voices[MAX_VOICES];
static ALPlayer *players;
static s32 curSamples;

/* Equal-power curve, as in n_env.c. */
static const s16 eqpower[128] = {
    32767, 32764, 32757, 32744, 32727, 32704, 32677, 32644, 32607, 32564, 32517, 32464, 32407,
    32344, 32277, 32205, 32127, 32045, 31958, 31866, 31770, 31668, 31561, 31450, 31334, 31213,
    31087, 30957, 30822, 30682, 30537, 30388, 30234, 30075, 29912, 29744, 29572, 29395, 29214,
    29028, 28838, 28643, 28444, 28241, 28033, 27821, 27605, 27385, 27160, 26931, 26698, 26461,
    26220, 25975, 25726, 25473, 25216, 24956, 24691, 24423, 24151, 23875, 23596, 23313, 23026,
    22736, 22442, 22145, 21845, 21541, 21234, 20924, 20610, 20294, 19974, 19651, 19325, 18997,
    18665, 18331, 17993, 17653, 17310, 16965, 16617, 16266, 15913, 15558, 15200, 14840, 14477,
    14113, 13746, 13377, 13006, 12633, 12258, 11881, 11503, 11122, 10740, 10357, 9971,  9584,
    9196,  8806,  8415,  8023,  7630,  7235,  6839,  6442,  6044,  5646,  5246,  4845,  4444,
    4042,  3640,  3237,  2833,  2429,  2025,  1620,  1216,  810,   405,   0
};

static Voice *voice_of(N_ALVoice *v) { return (Voice *)v->pvoice; }

static inline s32 clamp16(s32 x) {
    if (x > 32767) return 32767;
    if (x < -32768) return -32768;
    return x;
}

/* Sample data lives in the ROM (the wave bank is never copied to RAM). */
#ifdef N64RT_SAMPLE_BASE
/* Games whose wave tables hold offsets from a ROM address in a variable of
   theirs, which their own DMA routine adds (Turok 2: gAudioRomBase, the
   sample data's start, in __amDMA). */
extern s32 N64RT_SAMPLE_BASE;
#endif
static const u8 *sample_ptr(u32 base) {
    /* The cartridge's bus address (KSEG1 0xB0000000 or physical
       0x10000000), as BattleTanx's wave tables have: a ROM offset. */
    if ((base & 0xF0000000u) == 0xB0000000u || (base & 0xF0000000u) == 0x10000000u) base &= 0x0FFFFFFFu;
    else if (base >= 0x80000000u) return (const u8 *)base;
#ifdef N64RT_SAMPLE_BASE
    else base += (u32)N64RT_SAMPLE_BASE;
#endif
    if (base >= plat_rom_size) return NULL;
    return plat_rom + base;
}

static void decode_frame(Voice *v) {
    const u8 *p = v->data + 9 * v->nextFrame++;
    int scale = p[0] >> 4;
    int pred = p[0] & 0xF;
    const s16 *bk;
    s32 ix[16];
    s32 hist[2];
    int i, j, half;

    if (pred >= v->npredictors) pred = 0;
    bk = v->book + pred * v->order * 8;

    for (i = 0; i < 8; i++) {
        s32 hi = p[1 + i] >> 4, lo = p[1 + i] & 0xF;
        if (hi & 8) hi -= 16;
        if (lo & 8) lo -= 16;
        ix[i * 2] = hi << scale;
        ix[i * 2 + 1] = lo << scale;
    }

    hist[0] = v->dec[14];
    hist[1] = v->dec[15];
    for (half = 0; half < 2; half++) {
        const s32 *in = ix + half * 8;
        s16 *out = v->dec + half * 8;
        const s16 *last = bk + (v->order - 1) * 8;
        for (i = 0; i < 8; i++) {
            s32 acc = in[i] << 11;
            if (v->order == 2) {
                acc += bk[i] * hist[0] + bk[8 + i] * hist[1];
            } else if (v->order == 1) {
                acc += bk[i] * hist[1];
            }
            for (j = 0; j < i; j++) acc += last[i - 1 - j] * in[j];
            out[i] = clamp16(acc >> 11);
        }
        hist[0] = out[6];
        hist[1] = out[7];
    }
}

#ifdef N64RT_STREAM_NEXT
/* A third kind of sound (type 2), in a format of the game's own that its own
   code decodes: Turok 2's speech (adecNextFrame, which its alAdecPull calls on
   the N64). Each call gives the next N64RT_STREAM_LEN samples, or NULL at the
   end: silence from then on, until the sound player stops the voice. */
extern s16 *N64RT_STREAM_NEXT(void);
#define AL_STREAM_WAVE 2
#endif

/* A sound that stays silent here because of what it is: said once for each
   reason and place, as nothing else shows that an instrument is missing. */
static void silent(const char *why, const ALWaveTable *w) {
    static const char *said[16];
    static const void *of[16];
    static int n;
    int i;
    for (i = 0; i < n; i++)
        if (said[i] == why && of[i] == (w ? (const void *)w->base : NULL)) return;
    if (n == 16) return;
    said[n] = why;
    of[n++] = w ? (const void *)w->base : NULL;
    if (w) plat_log("n64rt audio: silent sound: %s (type %d, base %p, %d bytes)", why, w->type, w->base, (int)w->len);
    else plat_log("n64rt audio: silent sound: %s", why);
}

static s32 next_sample(Voice *v) {
    s32 s;
    if (v->ended) return 0;
#ifdef N64RT_STREAM_NEXT
    if (v->streaming) {
        if (v->streamLeft == 0) {
            v->stream = N64RT_STREAM_NEXT();
            if (v->stream == NULL) return 0;
            v->streamLeft = N64RT_STREAM_LEN;
        }
        v->streamLeft--;
        return *v->stream++;
    }
#endif
    if (v->loopCount != 0 && v->pos >= v->loopEnd) {
        v->pos = v->loopStart;
        if (v->loopCount != 0xFFFFFFFFu) v->loopCount--;
        if (v->adpcm) {
            /* The loop state is the decoded frame containing the loop start. */
            int i;
            for (i = 0; i < 16; i++) v->dec[i] = v->loopState[i];
            v->decIdx = v->loopStart & 0xF;
            v->nextFrame = (v->loopStart >> 4) + 1;
        }
    }
    if (v->pos >= v->total) {
        v->ended = 1;
        return 0;
    }
    if (v->adpcm) {
        if (v->decIdx == 16) {
            decode_frame(v);
            v->decIdx = 0;
        }
        s = v->dec[v->decIdx++];
    } else {
        const u8 *p = v->data + v->pos * 2;
        s = (s16)((p[0] << 8) | p[1]);
    }
    v->pos++;
    return s;
}

/* See plat.h. */
int n64rt_audio_pan_mode;
int n64rt_audio_fx = 1;

static void set_targets(Voice *v, int rampSamples) {
    int pan = v->pan;
    if (n64rt_audio_pan_mode == 1) {
        pan = 64;
    } else if (n64rt_audio_pan_mode == 2) {
        pan = ((pan - 64) >> 1) + 64;
    }
    v->tgtL = (float)((v->volume * eqpower[pan]) >> 15);
    v->tgtR = (float)((v->volume * eqpower[127 - pan]) >> 15);
    if (rampSamples <= 0) {
        v->curL = v->tgtL;
        v->curR = v->tgtR;
        v->rampLeft = 0;
    } else {
        v->incL = (v->tgtL - v->curL) / rampSamples;
        v->incR = (v->tgtR - v->curR) / rampSamples;
        v->rampLeft = rampSamples;
    }
}

static void stop_voice(Voice *v) {
    v->playing = 0;
    /* n_env.c resets the envelope on stop: the next note ramps up from 0. */
    v->volume = 0;
    v->curL = v->curR = v->tgtL = v->tgtR = 0;
    v->rampLeft = 0;
    v->frac = 0;
}

/* ------------------------------------------------------------------ */
/* Synthesizer API used by libmus                                       */
/* ------------------------------------------------------------------ */

void n_alSynAddPlayer(ALPlayer *client) {
    client->samplesLeft = curSamples;
    client->next = players;
    players = client;
}

void n_alSynRemovePlayer(ALPlayer *client) {
    ALPlayer **pp;
    for (pp = &players; *pp; pp = &(*pp)->next) {
        if (*pp == client) {
            *pp = client->next;
            return;
        }
    }
}

static unsigned int voicesTaken, voicesRefused; /* since the last log line */
s32 n_alSynAllocVoice(N_ALVoice *voice, ALVoiceConfig *vc) {
    static unsigned int serial;
    Voice *spare = NULL, *least = NULL;
    int i, used = 0, taken = 0;
    voice->priority = vc->priority;
    voice->unityPitch = vc->unityPitch;
    voice->fxBus = vc->fxBus;
    voice->table = NULL;
    voice->pvoice = NULL;
    for (i = 0; i < MAX_VOICES; i++) {
        Voice *v = &voices[i];
        if (!v->allocated) {
            if (spare == NULL) spare = v;
        } else if (!v->dying) {
            used++;
            /* As _allocatePVoice does when none is free: the least important
               voice, the oldest of those, if it is no more important than the
               new sound. */
            if (!v->taken && v->owner->priority <= voice->priority &&
                (least == NULL || v->owner->priority < least->owner->priority ||
                 (v->owner->priority == least->owner->priority && (int)(v->serial - least->serial) < 0)))
                least = v;
        }
    }
    if (used >= voiceLimit || spare == NULL) {
        if (least == NULL) {
            voicesRefused++;
            return 0;
        }
        voicesTaken++;
        least->owner->pvoice = NULL;
        least->owner = NULL;
        if (spare != NULL && least->playing) {
            /* Its sound fades out in 448 samples, in a place of its own. */
            *spare = *least;
            spare->dying = 1;
            spare->volume = 0;
            set_targets(spare, 448);
        }
        spare = least;
        taken = 1;
    }
    bzero(spare, sizeof(*spare));
    spare->allocated = 1;
    spare->owner = voice;
    spare->serial = ++serial;
    spare->taken = taken;
    spare->pan = 64;
    spare->step = FRAC_ONE;
    voice->pvoice = (void *)spare;
    return 1;
}

void n_alSynFreeVoice(N_ALVoice *voice) {
    Voice *v = voice_of(voice);
    if (v) {
        v->allocated = 0;
        v->playing = 0;
        voice->pvoice = NULL;
    }
}

void n_alSynStartVoice(N_ALVoice *voice, ALWaveTable *w) {
    Voice *v = voice_of(voice);
    if (!v) return;
    voice->table = w;

    v->playing = 0;
    v->loopStart = v->loopEnd = v->loopCount = 0;
    v->loopState = NULL;
#ifdef N64RT_STREAM_NEXT
    v->streaming = w->type == AL_STREAM_WAVE;
    v->streamLeft = 0;
    if (v->streaming) goto start;
#endif
    v->data = sample_ptr((u32)w->base);
    if (v->data == NULL) {
        silent("its samples are not in the ROM", w);
        return;
    }
    if (w->type != AL_ADPCM_WAVE && w->type != AL_RAW16_WAVE) silent("not a kind played here", w);
    if (w->type == AL_ADPCM_WAVE) {
        ALADPCMBook *book = w->waveInfo.adpcmWave.book;
        ALADPCMloop *loop = w->waveInfo.adpcmWave.loop;
        v->adpcm = 1;
        v->book = book->book;
        v->order = book->order;
        v->npredictors = book->npredictors;
        v->total = (u32)(w->len / 9) * 16;
        if (v->order < 1 || v->order > 2) {
            silent("its codebook is not one played here", w);
            return;
        }
        if (loop) {
            v->loopStart = loop->start;
            v->loopEnd = loop->end;
            v->loopCount = loop->count;
            v->loopState = loop->state;
        }
    } else {
        ALRawLoop *loop = w->waveInfo.rawWave.loop;
        v->adpcm = 0;
        v->total = (u32)w->len / 2;
        if (loop) {
            v->loopStart = loop->start;
            v->loopEnd = loop->end;
            v->loopCount = loop->count;
        }
    }
    if (v->loopEnd > v->total || v->loopStart >= v->loopEnd) v->loopCount = 0;
#ifdef N64RT_AUDIO_TRACE
    {
        static int n;
        if (n++ < 30)
            plat_log("VOICE base %p len %d type %d order %d npred %d loop %u-%u x%d pitch %d",
                     w->base, (int)w->len, w->type, v->adpcm ? v->order : -1, v->adpcm ? v->npredictors : -1,
                     (unsigned)v->loopStart, (unsigned)v->loopEnd, (int)v->loopCount, (int)(v->step * 100 / FRAC_ONE));
    }
#endif

#ifdef N64RT_STREAM_NEXT
start:
#endif
    v->pos = 0;
    v->nextFrame = 0;
    v->decIdx = 16;
    bzero(v->dec, sizeof(v->dec));
    v->ended = 0;
    v->frac = 0;
    v->s0 = next_sample(v);
    v->s1 = next_sample(v);
    v->playing = 1;
}

void n_alSynStopVoice(N_ALVoice *voice) {
    Voice *v = voice_of(voice);
    if (v) stop_voice(v);
}

void n_alSynSetVol(N_ALVoice *voice, s16 volume, ALMicroTime t) {
    Voice *v = voice_of(voice);
    if (!v) return;
#ifdef N64RT_LINEAR_VOLUME
    /* Rare's env.c takes the volume as it is, (v + v) / 2 where the others
       have v * v: a note at half volume came out at a quarter. */
    v->volume = volume;
#else
    /* Non-linear mapping "to give something close to loudness" (n_env.c). */
    v->volume = ((s32)volume * (s32)volume) >> 15;
#endif
    set_targets(v, (s32)((float)t * synthRate / 1000000.0f + 0.5f));
}

void n_alSynSetPan(N_ALVoice *voice, u8 pan) {
    Voice *v = voice_of(voice);
    if (!v) return;
    v->pan = pan > 127 ? 127 : pan;
    set_targets(v, v->rampLeft > 0 ? v->rampLeft : 64);
}

void n_alSynSetFXMix(N_ALVoice *voice, u8 fxmix) {
    Voice *v = voice_of(voice);
    if (!v) return;
    v->fxMix = fxmix > 127 ? 127 : fxmix;
}

void n_alSynSetPitch(N_ALVoice *voice, f32 pitch) {
    Voice *v = voice_of(voice);
    if (!v) return;
    if (pitch < 0.0f) pitch = 0.0f;
    if (pitch > 2.0f) pitch = 2.0f; /* the RSP resampler's limit */
    v->step = (u32)(pitch * FRAC_ONE);
}

/* ------------------------------------------------------------------ */
/* Reverb                                                               */
/* ------------------------------------------------------------------ */

/*
 * For a game whose reverb is not known here, or is one game_fx below does not
 * play: a plain feedback network with delay lengths and decay like
 * AL_FX_BIGROOM's, four parallel damped combs into two all-passes.
 */
#define NCOMB 4
#define NAP 2
static const int combLen[NCOMB] = { 1687, 2053, 2389, 2741 };
static const int apLen[NAP] = { 347, 113 };
static float combBuf[NCOMB][2741];
static float combLp[NCOMB];
static int combPos[NCOMB];
static float apBuf[NAP][347];
static int apPos[NAP];

static float reverb_tick(float in) {
    float out = 0.0f;
    int i;
    for (i = 0; i < NCOMB; i++) {
        float y = combBuf[i][combPos[i]];
        combLp[i] = y * 0.6f + combLp[i] * 0.4f;
        combBuf[i][combPos[i]] = in + combLp[i] * 0.72f;
        if (++combPos[i] >= combLen[i]) combPos[i] = 0;
        out += y;
    }
    out *= 0.25f;
    for (i = 0; i < NAP; i++) {
        float d = apBuf[i][apPos[i]];
        float y = d - 0.5f * out;
        apBuf[i][apPos[i]] = out + 0.5f * y;
        if (++apPos[i] >= apLen[i]) apPos[i] = 0;
        out = y;
    }
    return out;
}

/* The game's own reverb (AL_FX_CUSTOM, or one of libultra's), as libultra's
   alFxPull runs it: one delay line of 16-bit samples with taps, each
   section a pair of them with
   feedback, feed-forward, an output gain and a one-pole low-pass. A long
   bass note comes out several times louder or softer depending on the
   delays, so the plain reverb above does not do for a game whose music
   leans on its own. A section set up with a chorus rate reads its second tap
   through the resampler, for good: also at rate 0 (Donald Duck gives every
   section one at the start and then its real values, n64rt_audio_fx_param),
   where the resampler still softens what it passes. What it reads is not
   written back to the line. */
#define FX_SECTIONS 8
#define FX_MAXLEN 16384
/* libultra's block: taps closer than this read what the block before left.
   n_audio's is 184 (N64RT_FX_CHUNK; NuSystem is on n_audio). */
#ifdef N64RT_FX_CHUNK
#define FX_CHUNK N64RT_FX_CHUNK
#elif defined(N64RT_AUDIO_CLASSIC)
#define FX_CHUNK 160
#else
#define FX_CHUNK 184
#endif
static struct {
    s32 in, out, fb, ff, gain, fc, fgain, y;
    /* The chorus (libultra's names): how far the tap swings and how fast, where
       the swing is, and how many samples it is off its place. */
    int rs;
    float rsinc, rsgain, rsval, rsfrac;
    s32 rsdelta;
    u32 accu;
    s16 last[4];
} fxSec[FX_SECTIONS];
static int fxCount, fxLen, fxPos;
static s16 fxLine[FX_MAXLEN];

/* One of a section's eight values, numbered as in the game's table (alFxParamHdl). */
static void game_fx_set(int i, int what, s32 v) {
    switch (what) {
    case 0: fxSec[i].in = v & ~7; break;
    case 1: fxSec[i].out = v & ~7; break;
    case 2: fxSec[i].fb = (s16)v; break;
    case 3: fxSec[i].ff = (s16)v; break;
    case 4: fxSec[i].gain = (s16)v; break;
    case 5: fxSec[i].rsinc = (float)v / 1000.0f * 2.0f / synthRate; break;
    case 6: fxSec[i].rsgain = (float)v / 173123.404906676f * (fxSec[i].out - fxSec[i].in); break;
    case 7:
        fxSec[i].fc = (s16)v >> 1; /* _init_lpfilter: Q14 */
        fxSec[i].fgain = 16384 - fxSec[i].fc;
        break;
    }
}

static void game_fx_init(const s32 *p) {
    int i, k, n = p[0], len = p[1];
    fxCount = 0;
    if (n < 1 || n > FX_SECTIONS || len > FX_MAXLEN) {
        plat_report("n64rt audio: the game's reverb (%d sections, %d samples) is not one played here: a plain one", n, len);
        return;
    }
    bzero(fxSec, sizeof(fxSec));
    for (i = 0, p += 2; i < n; i++, p += 8) {
        if (p[1] > len) {
            plat_report("n64rt audio: the game's reverb, section %d is not one played here: a plain one", i);
            return;
        }
        for (k = 0; k < 8; k++) game_fx_set(i, k, p[k]);
        fxSec[i].rs = p[5] != 0;
        fxSec[i].rsval = 1.0f;
    }
    bzero(fxLine, sizeof(fxLine));
    fxLen = len;
    fxPos = 0;
    fxCount = n;
    plat_log("n64rt audio: reverb of %d sections, %d samples", n, len);
}

/* Another of the game's reverbs, given whole (libmus's MusSetFxType). */
void n64rt_audio_fx_load(const s32 *p) { game_fx_init(p); }

/* Libultra's own (drvrnew.c, the same in n_audio and libmus), by type:
   AL_FX_SMALLROOM, BIGROOM, CHORUS, FLANGE, ECHO. */
void n64rt_audio_fx_type(int type) {
#define MS *40 /* (its "ms") */
    static const s32 none[] = { 1, 20 MS, 0, 5 MS, 0, 0, 0, 0, 0, 0 }; /* libmus's: nothing heard of it */
    static const s32 smallroom[] = { 3, 100 MS, 0, 54 MS, 9830, -9830, 0, 0, 0, 0,
                                     19 MS, 38 MS, 3276, -3276, 0x3FFF, 0, 0, 0, 0, 60 MS, 5000, 0, 0, 0, 0, 0x5000 };
    static const s32 bigroom[] = { 4, 100 MS, 0, 66 MS, 9830, -9830, 0, 0, 0, 0,
                                   22 MS, 54 MS, 3276, -3276, 0x3FFF, 0, 0, 0, 66 MS, 91 MS, 3276, -3276, 0x3FFF, 0, 0, 0,
                                   0, 94 MS, 8000, 0, 0, 0, 0, 0x5000 };
    static const s32 chorus[] = { 1, 20 MS, 0, 5 MS, 0x4000, 0, 0x7FFF, 7600, 700, 0 };
    static const s32 flange[] = { 1, 20 MS, 0, 5 MS, 0, 0x5FFF, 0x7FFF, 380, 500, 0 };
    static const s32 echo[] = { 1, 200 MS, 0, 179 MS, 12000, 0, 0x7FFF, 0, 0, 0 };
#undef MS
    static const s32 *const all[] = { none, smallroom, bigroom, chorus, flange, echo };
    if (type >= 0 && type < 6) game_fx_init(all[type]);
}

/* The synthesizer's voices, for a game that does not set it up through the
   runtime's alInit. */
void n64rt_audio_voices(int n) {
    if (n < 1) return;
    voiceLimit = n < MAX_VOICES - 4 ? n : MAX_VOICES - 4;
    plat_log("n64rt audio: %d voices", n);
}

/* What the game sets its synthesizer up with: how many voices, its reverb. */
static void setup_from_config(const ALSynConfig *c) {
    int type = *(const u8 *)&c->fxType; /* (Rare's config has one for each of two effect buses: the first) */
    if (type == AL_FX_NONE) n64rt_audio_fx = 0; /* no effect: the bus goes straight to the output */
    else if (type != AL_FX_CUSTOM) n64rt_audio_fx_type(type);
    else if (c->params != NULL) game_fx_init(c->params);
    n64rt_audio_voices(c->maxPVoices);
}

/* alSynSetFXParam: 2 + 8 * section + value. */
void n64rt_audio_fx_param(int id, s32 v) {
    int i = (id - 2) / 8;
    if (id >= 2 && i < fxCount && ((id - 2) % 8 > 1 || (v >= 0 && v <= fxLen))) game_fx_set(i, (id - 2) % 8, v);
}

/* n samples of the delay line, `back` samples behind the input. */
static void fx_get(s16 *b, int back, int n) {
    int i, p = fxPos - back;
    if (p < 0) p += fxLen;
    if (p >= fxLen) p -= fxLen;
    for (i = 0; i < n; i++) {
        b[i] = fxLine[p];
        if (++p == fxLen) p = 0;
    }
}
static void fx_put(const s16 *b, int back, int n) {
    int i, p = fxPos - back;
    if (p < 0) p += fxLen;
    for (i = 0; i < n; i++) {
        fxLine[p] = b[i];
        if (++p == fxLen) p = 0;
    }
}

/* The second tap of a section with a chorus (_loadOutputBuffer): as many
   samples as the swing asks for, brought to n by the resampler. Its filter is
   the N64's at a whole step; between two it goes over to the next one's. */
static void fx_chorus(int k, s16 *b, int n) {
    static s16 raw[4 + 2 * FX_CHUNK + 4];
    s32 len = fxSec[k].out - fxSec[k].in, count, ratio, i, at = 0;
    float d, want;
    u32 accu = fxSec[k].accu;
    fxSec[k].rsval += fxSec[k].rsinc * n;
    if (fxSec[k].rsval > 2.0f) fxSec[k].rsval -= 4.0f;
    d = (fxSec[k].rsval < 0 ? -fxSec[k].rsval : fxSec[k].rsval) - 1.0f;
    d = len ? (float)(s32)(fxSec[k].rsgain * d / len * 32768.0f) / 32768.0f : 0.0f;
    want = fxSec[k].rsfrac + (1.0f - d) * n;
    count = (s32)want;
    if (count > 2 * FX_CHUNK) count = 2 * FX_CHUNK;
    fxSec[k].rsfrac = want - count;
    ratio = (s32)((1.0f - d) * 65536.0f);
    for (i = 0; i < 4; i++) raw[i] = fxSec[k].last[i];
    fx_get(raw + 4, fxSec[k].out - fxSec[k].rsdelta, count + 4);
    for (i = 0; i < n; i++) {
        const s16 *x = raw + at;
        s32 y = x[0] * 3129 + x[1] * 26285 + x[2] * 3398 - x[3] * 33;
        if (accu) { /* never at rate 0 */
            s32 z = x[3] * 3129 + x[2] * 26285 + x[1] * 3398 - x[0] * 33;
            y += (s32)(((s64)(z - y) * accu) >> 16);
        }
        b[i] = clamp16(y >> 15);
        accu += ratio;
        at += accu >> 16;
        accu &= 0xFFFF;
        if (at > count + 4) at = count + 4;
    }
    for (i = 0; i < 4; i++) fxSec[k].last[i] = raw[at + i];
    fxSec[k].accu = accu;
    fxSec[k].rsdelta += count - n;
}

/* wet: the voices' effect sends, (left + right) / 2; replaced by the
   reverb's output, the same for both sides. */
static void game_fx(s32 *wet, int n) {
    static s16 a[FX_CHUNK], b[FX_CHUNK];
    int i, k;
    for (i = 0; i < n; i++) a[i] = clamp16((wet[i] * 23170) >> 14); /* .707 L + .707 R */
    fx_put(a, 0, n);
    for (i = 0; i < n; i++) wet[i] = 0;
    for (k = 0; k < fxCount; k++) {
        s32 ff = fxSec[k].ff, fb = fxSec[k].fb, gain = fxSec[k].gain;
        if (fxSec[k].rs && !fb && !gain) continue; /* nobody hears it */
        fx_get(a, fxSec[k].in, n);
        if (fxSec[k].rs) fx_chorus(k, b, n);
        else fx_get(b, fxSec[k].out, n);
        if (ff)
            for (i = 0; i < n; i++) b[i] = clamp16(b[i] + ((a[i] * ff) >> 15));
        if (fb) {
            for (i = 0; i < n; i++) a[i] = clamp16(a[i] + ((b[i] * fb) >> 15));
            fx_put(a, fxSec[k].in, n);
        }
        if (fxSec[k].fc) {
            s32 y = fxSec[k].y, fc = fxSec[k].fc, fg = fxSec[k].fgain;
            for (i = 0; i < n; i++) b[i] = y = clamp16((b[i] * fg + y * fc) >> 14);
            fxSec[k].y = y;
        }
        if (!fxSec[k].rs) fx_put(b, fxSec[k].out, n);
        if (gain)
            for (i = 0; i < n; i++) wet[i] = clamp16(wet[i] + ((b[i] * gain) >> 15));
    }
    fxPos += n;
    if (fxPos >= fxLen) fxPos -= fxLen;
}

/* ------------------------------------------------------------------ */
/* Mixing                                                               */
/* ------------------------------------------------------------------ */

/* Integer mixing: on the Wii's CPU every int/float conversion goes through
   memory (no direct instruction), and the float version did one per voice
   per sample, the busiest code in a Diddy Kong Racing race. Gains and ramps
   are fixed point here (gain Q8 of the voice's 0..32767 volume, the effect
   sends Q15 as eqpower), the same products as before up to rounding. */
static s32 mixL[CHUNK], mixR[CHUNK], mixWet[CHUNK];
static int mixAt; /* where in them this stretch starts (the game's reverb works in whole blocks) */

static void mix_voice(Voice *v, int n) {
    s32 dryQ = eqpower[v->fxMix];
    s32 wetQ = eqpower[127 - v->fxMix];
    s32 gl = (s32)(v->curL * 256.0f), gr = (s32)(v->curR * 256.0f);
    s32 il = (s32)(v->incL * 256.0f), ir = (s32)(v->incR * 256.0f);
    int ramping = v->rampLeft > 0;
    /* Reverb off (Diddy Kong Racing's alFXEnabled): alFxPull hands on what the
       voices sent to it as it came, so it is heard, without the echo. */
    if (!n64rt_audio_fx) {
        dryQ += wetQ;
        wetQ = 0;
    }
    s32 *outL = mixL + mixAt, *outR = mixR + mixAt, *outWet = mixWet + mixAt;
    int i;
    for (i = 0; i < n; i++) {
        s32 smp = v->s0 + (((v->s1 - v->s0) * (s32)(v->frac >> 1)) >> 15);
        s32 l = (smp * (gl >> 8)) >> 15;
        s32 r = (smp * (gr >> 8)) >> 15;
        outL[i] += (l * dryQ) >> 15;
        outR[i] += (r * dryQ) >> 15;
        outWet[i] += ((l + r) * wetQ) >> 16;

        if (v->rampLeft > 0) {
            if (--v->rampLeft == 0) {
                gl = (s32)(v->tgtL * 256.0f);
                gr = (s32)(v->tgtR * 256.0f);
            } else {
                gl += il;
                gr += ir;
            }
        }
        v->frac += v->step;
        while (v->frac >= FRAC_ONE) {
            v->frac -= FRAC_ONE;
            v->s0 = v->s1;
            v->s1 = next_sample(v);
        }
    }
    if (ramping) {
        /* The ramp's position, back in the voice's own units. */
        if (v->rampLeft == 0) {
            v->curL = v->tgtL;
            v->curR = v->tgtR;
        } else {
            v->curL = gl * (1.0f / 256.0f);
            v->curR = gr * (1.0f / 256.0f);
        }
    }
}

/* last: nothing more to mix in this call (a block may end short). */
static void mix_chunk(s16 *out, int n, int last) {
    int i;
    for (i = mixAt; i < mixAt + n; i++) mixL[i] = mixR[i] = mixWet[i] = 0;
    for (i = 0; i < MAX_VOICES; i++) {
        Voice *v = &voices[i];
        if (v->allocated && v->playing) {
            if (v->ended && v->s0 == 0 && v->s1 == 0) {
                if (v->dying) v->allocated = 0;
                continue;
            }
            mix_voice(v, n);
            if (v->dying && v->rampLeft == 0) v->allocated = 0;
        }
    }
    if (fxCount) {
        out -= mixAt * 2;
        mixAt += n;
        if (mixAt < FX_CHUNK && !last) return;
        n = mixAt;
        mixAt = 0;
        game_fx(mixWet, n);
        for (i = 0; i < n; i++) {
            out[i * 2] = clamp16(mixL[i] + mixWet[i]);
            out[i * 2 + 1] = clamp16(mixR[i] + mixWet[i]);
        }
        return;
    }
    for (i = 0; i < n; i++) {
        s32 rv = (s32)reverb_tick((float)mixWet[i]);
        out[i * 2] = clamp16(mixL[i] + rv);
        out[i * 2 + 1] = clamp16(mixR[i] + rv);
    }
}

/* For a hang report: the synthesizer's clock and its players. */
#ifdef N64RT_AUDIO_CLASSIC
static unsigned int ring_fill(void);
static s32 lastFrameLen;
static unsigned int frameCalls, frameDone;
#endif
void n64rt_audio_report(void) {
    ALPlayer *p;
    int n = 0;
    plat_report("  synthesizer: %d samples mixed", (int)curSamples);
#ifdef N64RT_AUDIO_CLASSIC
    plat_report("  synthesizer: last frame %d samples, output ring %u frames, frames started %u finished %u",
                (int)lastFrameLen, ring_fill(), frameCalls, frameDone);
#endif
    for (p = players; p && n < 8; p = p->next, n++)
        plat_report("  synthesizer player %p: due at %d", (void *)p, (int)p->samplesLeft);
}

/* Run the music driver's callbacks and mix `frames` stereo frames. */
static void render_frames(short *out, int frames) {
    if (players == NULL) {
        bzero(out, frames * 2 * sizeof(short));
        return;
    }
    while (frames > 0) {
        int n = frames < CHUNK ? frames : CHUNK;
        ALPlayer *p;
        /* Run the music driver's callbacks that are due, as n_alAudioFrame does. */
        for (p = players; p; p = p->next) {
            int guard = 0;
            while (p->samplesLeft - curSamples <= 0 && guard++ < 8) {
                ALMicroTime us = (*p->handler)(p->clientData);
                p->samplesLeft += (s32)((float)us * synthRate / 1000000.0f + 0.5f);
            }
            if (p->samplesLeft - curSamples < n) n = p->samplesLeft - curSamples;
        }
        if (n <= 0) n = 1;
        if (fxCount && n > FX_CHUNK - mixAt) n = FX_CHUNK - mixAt;
        mix_chunk(out, n, n == frames);
        out += n * 2;
        frames -= n;
        curSamples += n;
    }
}

#ifndef N64RT_AUDIO_CLASSIC
void n64rt_audio_render(short *out, int frames) {
    render_frames(out, frames);
    nuAuFrameCounter++;
}

/* ------------------------------------------------------------------ */
/* NuSystem audio manager                                               */
/* ------------------------------------------------------------------ */

void nuAuStlMgrInit(void *heap_ptr, u32 size, ALSynConfig *synConfig) {
    nuAuTaskStop = NU_AU_TASK_RUN;
    alHeapInit(&nuAuHeap, heap_ptr, size);
    synConfig->heap = &nuAuHeap;
    synConfig->outputRate = synthRate;
    setup_from_config(synConfig);
    plat_log("n64rt audio: synthesizer ready, %d Hz, heap %p (%u bytes)", synthRate, heap_ptr,
             (unsigned)size);
}
#else
/* ------------------------------------------------------------------ */
/* Classic audio library                                                */
/* ------------------------------------------------------------------ */

/*
 * On the N64 the game's audio thread calls alAudioFrame() each retrace to get
 * a command list, the RSP turns that into samples in outBuf, and the buffer
 * is queued on the audio interface with osAiSetNextBuffer(). Here
 * alAudioFrame() mixes the samples into outBuf directly and returns a
 * one-command list so the game still schedules its (empty) task and queues
 * the buffer. Queued buffers go into a ring that the platform's audio output
 * drains, resampled from the game's rate to the Wii's 32 kHz. osAiGetLength()
 * paces the game's audio thread and answers as the N64 would (ai_fifo.h).
 */
#include "ai_fifo.h"
#define RING_FRAMES 8192 /* power of two */
static short ring[RING_FRAMES * 2];
static volatile unsigned int ringHead, ringTail; /* in frames; head = next write */
static unsigned int ringFrac;                    /* resampling position, 16.16 */
static short lastOut[2];

static unsigned int ring_fill(void) { return (ringHead - ringTail) & (RING_FRAMES - 1); }

static s32 lastFrameLen;
static unsigned int frameCalls, frameDone;
Acmd *alAudioFrame(Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen) {
    lastFrameLen = outLen;
    frameCalls++;
    render_frames(outBuf, outLen);
    frameDone++;
    cmdList->words.w0 = 0; /* A_SPNOOP */
    cmdList->words.w1 = 0;
    *cmdLen = 1;
    return cmdList + 1;
}

u32 osAiGetLength(void) {
    unsigned int taken, left;
    do { /* (the output's thread can come in between) */
        taken = aiTaken;
        left = ai_left(ring_fill(), synthRate);
    } while (taken != aiTaken);
    return left * 4;
}
#ifdef N64RT_AI_FIFO_STATUS
/* "FIFO full" once two of the game's buffers are waiting, as the N64's
   audio interface holds two: for games that make audio frames until it is
   full (Turok 2's __amMain), which never stop otherwise. One or two more once
   the sound has run dry (aiReserve, ai_fifo.h): with four players at 60 fps the
   game's sound thread waits up to 27 ms for the drawing, and a fifth of the
   sound was missing on the Wii at the start of a match (2026-12-30). */
static unsigned int aiLastFrames;
static unsigned int aiPlayed; /* frames played since the last AI event */
extern void n64rt_ai_event(void);
u32 osAiGetStatus(void) {
    unsigned int fill = ring_fill();
    u32 status = 0;
    if (fill > 0) status |= 1u << 30; /* AI_STATUS_DMA_BUSY */
    if (aiLastFrames != 0 && fill >= 2 * aiLastFrames + aiReserve) status |= 1u << 31; /* AI_STATUS_FIFO_FULL */
    return status;
}
#else
u32 osAiGetStatus(void) {
    unsigned int taken, status;
    do { /* (the output's thread can come in between) */
        unsigned int fill = ring_fill();
        taken = aiTaken;
        status = 0;
        if (fill > ai_played(synthRate)) status |= 1u << 30; /* AI_STATUS_DMA_BUSY */
        if (ai_full(fill, synthRate)) status |= 1u << 31;    /* AI_STATUS_FIFO_FULL */
    } while (taken != aiTaken);
    return status;
}
#endif
s32 osAiSetFrequency(u32 hz) {
    synthRate = (int)hz;
    plat_log("n64rt audio: synthesizer at %u Hz", (unsigned)hz);
    return (s32)hz;
}
s32 osAiSetNextBuffer(void *buf, u32 bytes) {
    const short *src = (const short *)buf;
    unsigned int frames = bytes / 4, i;
#ifdef N64RT_AI_FIFO_STATUS
    aiLastFrames = frames;
#endif
    if (frames > RING_FRAMES - 1 - ring_fill()) { /* interface busy */
        aiDropped++;
        return -1;
    }
    for (i = 0; i < frames; i++) {
        unsigned int w = (ringHead + i) & (RING_FRAMES - 1);
        ring[w * 2] = src[i * 2];
        ring[w * 2 + 1] = src[i * 2 + 1];
    }
    ai_queue(frames, ring_fill(), synthRate);
    ringHead = (ringHead + frames) & (RING_FRAMES - 1);
    return 0;
}

/* How often the ring ran dry in the middle of a block since the last call, and
   for how many samples of the output (gaps in the sound; for the log). */
static unsigned int ringGaps, ringGapSamples;
unsigned int n64rt_audio_gaps(unsigned int *samples, unsigned int *wait, unsigned int *dropped) {
    unsigned int n = ringGaps;
    *wait = n64rt_audio_queue(synthRate, dropped);
    if (voicesTaken + voicesRefused != 0)
        plat_log("n64rt audio: all %d voices busy: %u taken over, %u sounds without one", voiceLimit, voicesTaken, voicesRefused);
    voicesTaken = voicesRefused = 0;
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
    unsigned int step = (unsigned int)(((unsigned long long)synthRate << 16) / 32000);
    int i;
#ifdef N64RT_AI_FIFO_STATUS
    unsigned int tail0 = ringTail, posted = 0;
#endif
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
            /* Underrun: fade the held sample out instead of clicking. */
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
#ifdef N64RT_AI_FIFO_STATUS
    /* One AI event per game buffer played (at most two at a time, as the
       N64's FIFO holds two). */
    aiPlayed += (ringTail - tail0) & (RING_FRAMES - 1);
    while (aiLastFrames != 0 && aiPlayed >= aiLastFrames && posted < 2) {
        aiPlayed -= aiLastFrames;
        posted++;
        n64rt_ai_event();
    }
    if (aiPlayed > 2 * aiLastFrames) aiPlayed = 0;
#endif
}

void alSynAddPlayer(ALSynth *s, ALPlayer *client) { (void)s; n_alSynAddPlayer(client); }
s32 alSynAllocVoice(ALSynth *s, ALVoice *v, ALVoiceConfig *vc) { (void)s; return n_alSynAllocVoice(v, vc); }
void alSynFreeVoice(ALSynth *s, ALVoice *v) { (void)s; n_alSynFreeVoice(v); }
void alSynStartVoice(ALSynth *s, ALVoice *v, ALWaveTable *w) { (void)s; n_alSynStartVoice(v, w); }
void alSynStopVoice(ALSynth *s, ALVoice *v) { (void)s; n_alSynStopVoice(v); }
void alSynSetVol(ALSynth *s, ALVoice *v, s16 vol, ALMicroTime delta) { (void)s; n_alSynSetVol(v, vol, delta); }
void alSynSetPitch(ALSynth *s, ALVoice *v, f32 ratio) { (void)s; n_alSynSetPitch(v, ratio); }
void alSynSetPan(ALSynth *s, ALVoice *v, ALPan pan) { (void)s; n_alSynSetPan(v, pan); }
void alSynSetFXMix(ALSynth *s, ALVoice *v, u8 fxmix) { (void)s; n_alSynSetFXMix(v, fxmix); }
/* libultra's sequence and sound players (Pilotwings 64) start voices with
   all their parameters at once. */
void alSynStartVoiceParams(ALSynth *s, ALVoice *v, ALWaveTable *w, f32 pitch, s16 vol, ALPan pan, u8 fxmix,
                           ALMicroTime t) {
    (void)s;
    n_alSynSetPitch(v, pitch);
    n_alSynSetVol(v, vol, t);
    n_alSynSetPan(v, pan);
    n_alSynSetFXMix(v, fxmix);
    n_alSynStartVoice(v, w);
}
/* Voices are never stolen here (the mixer has more than the game asks for). */
void alSynSetPriority(ALSynth *s, ALVoice *v, s16 priority) {
    (void)s;
    v->priority = priority; /* which voice is taken over when all are busy */
}

void alHeapInit(ALHeap *hp, u8 *base, s32 len) {
    hp->base = hp->cur = base;
    hp->len = len;
    hp->count = 0;
}
void *alHeapDBAlloc(u8 *file, s32 line, ALHeap *hp, s32 num, s32 size) {
    s32 bytes = (num * size + 15) & ~15;
    u8 *p = NULL;
    (void)file; (void)line;
    if (hp->cur + bytes <= hp->base + hp->len) {
        p = hp->cur;
        hp->cur += bytes;
    }
    return p;
}
void alLink(ALLink *element, ALLink *after) {
    element->next = after->next;
    element->prev = after;
    if (after->next) after->next->prev = element;
    after->next = element;
}
void alUnlink(ALLink *element) {
    if (element->next) element->next->prev = element->prev;
    if (element->prev) element->prev->next = element->next;
}
void alInit(ALGlobals *g, ALSynConfig *c) {
    g->drvr.outputRate = c->outputRate;
    g->drvr.heap = c->heap;
    synthRate = c->outputRate;
    setup_from_config(c);
}
void alClose(ALGlobals *g) { (void)g; }
#endif

int n64rt_audio_active_voices(void) {
    int i, n = 0;
    for (i = 0; i < MAX_VOICES; i++)
        if (voices[i].allocated && voices[i].playing && !voices[i].ended) n++;
    return n;
}
