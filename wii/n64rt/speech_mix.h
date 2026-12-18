/* speech_mix.h: the speech streams' mixer of the Factor 5 "MORT" GSM
   speech player (Rugrats: Scavenger Hunt's mix_stream_channels, the Elmo
   games' func_8005173C), included by a game's stubs file. On the N64 it
   adds audio microcode commands after the synthesizer's that resample each
   playing stream from its ring buffer (0xA00 samples), scale it by the
   stream's left and right gains and add it to the frame's output, 184
   samples at a time. The runtime runs no audio microcode, so the same is
   done here, straight into the output the synthesizer has written (linear
   interpolation where the microcode has a 4-tap filter). The streams'
   bookkeeping (how far each has played, refills) is the game's own. Needs
   u8/u16/u32/s16/s32/f32. */
#ifndef N64RT_SPEECH_MIX_H
#define N64RT_SPEECH_MIX_H

/* A stream (0x1200 bytes; the Elmo decomps' include/codec/stream.h): the
   GSM decoder's state, the bit ring buffer, then the voice. */
typedef struct {
    u8 pad0000[0x11D4];
    u32 play_pos;       /* PCM ring: bytes consumed by the voice */
    u8 pad11D8[5];
    u8 state;           /* 3: playing */
    u8 pad11DE[2];
    u32 pcm;            /* the PCM ring (0xA00 samples) */
    void *rs_state;
    u16 id;             /* 0xFFFF: free */
    u8 first;
    u8 pad11EB;
    f32 frac;           /* resampler position */
    f32 pitch;          /* sample rate / output rate */
    u32 pending;        /* samples played since the game last looked */
    u16 volL;
    u16 volR;
    u8 pad11FC[4];
} SpeechStream;

static s16 speech_clamp(s32 v) { return (s16)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

/* streams[0..count): the game's stream table; consume(stream, samples):
   its function that moves the ring on by what was played. */
static void speech_mix(SpeechStream *streams, s32 count, void (*consume)(SpeechStream *, u32),
                       s16 *outBuf, s32 outLen) {
    s32 i, active = 0;
    for (i = 0; i < count; i++) {
        SpeechStream *c = &streams[i];
        if (c->id != 0xFFFF && c->state == 3) {
            active++;
            if (c->pending != 0) {
                consume(c, c->pending);
                c->pending = 0;
            }
        }
    }
    if (active == 0) return;
    while (outLen > 0) {
        s32 n = outLen > 184 ? 184 : outLen;
        for (i = 0; i < count; i++) {
            SpeechStream *c = &streams[i];
            const s16 *ring;
            u32 pos;
            f32 frac0, fraction;
            s32 samples, k, gl, gr;
            if (c->id == 0xFFFF || c->state != 3) continue;
            ring = (const s16 *)(c->pcm | 0x80000000u);
            pos = c->play_pos + c->pending;
            frac0 = c->frac;
            fraction = frac0 + c->pitch * n;
            samples = (s32)fraction;
            c->frac = fraction - samples;
            gl = (s16)c->volL;
            gr = (s16)c->volR;
            for (k = 0; k < n; k++) {
                f32 p = frac0 + c->pitch * k;
                s32 ip = (s32)p;
                f32 f = p - ip;
                s32 a = ring[(pos + ip) % 0xA00], b = ring[(pos + ip + 1) % 0xA00];
                s32 v = a + (s32)((b - a) * f);
                outBuf[2 * k] = speech_clamp(outBuf[2 * k] + ((v * gl) >> 15));
                outBuf[2 * k + 1] = speech_clamp(outBuf[2 * k + 1] + ((v * gr) >> 15));
            }
            c->first = 0;
            c->pending += samples;
        }
        outBuf += n * 2;
        outLen -= n;
    }
}

#endif
