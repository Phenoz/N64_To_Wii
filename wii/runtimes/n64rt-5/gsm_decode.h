/* gsm_decode.h: included by a game's stubs file, which maps the
   functions to the game's addresses. Needs u8/s16/s32 and memset. */
#ifndef N64RT_GSM_DECODE_H
#define N64RT_GSM_DECODE_H

/* A GSM 06.10 speech decoder's hand-written MIPS assembly, in C: the one
   in Rugrats: Scavenger Hunt (src/runtime/gsm_*.S, and the short-term
   filter's sample loop at 0x80045890, which the decomp keeps as data) and
   in both Elmo games (asm/codec/mort_synth.s). Translated from Rugrats'
   disassembly (2026-12-07); Elmo's routines have the same structure and
   state offsets. GSM 06.10's reference decoder, but in plain 32-bit
   arithmetic: no saturation, values stored to 16 bits where the assembly
   stores halfwords. The state: dp[160] (the reconstructed residual) at 0,
   the short-term filter's v[8] as words at 0x140, the de-emphasis memory
   at 0x164, the lag at 0x166, the LARs of two frames at 0x168 and which
   is new at 0x188 (gsm_decode_lar.c). */
static s32 gsm_mult_r(s32 a, s32 b) { return (s32)((u32)a * (u32)b + 0x4000u) >> 15; }

/* RPE decoding: xmc's 13 pulses dequantised in place, placed on the grid
   (from mc, every third sample) in erp[40]. */
static void gsm_rpe_decode(s16 xmax, s16 mc, s16 *xmc, s16 *erp) {
    static const s8 expmant[8] = { (s8)0xC7, (s8)0xD7, (s8)0xE3, (s8)0xE7, (s8)0xF1, (s8)0xF3, (s8)0xF5, (s8)0xF7 };
    s32 exp, mant, fac, shift, round, i;
    if (xmax > 7) {
        exp = (xmax - 8) >> 3;
        mant = xmax & 7;
    } else {
        exp = expmant[xmax] >> 4;
        mant = expmant[xmax] & 7;
    }
    fac = (mant << 11) + 0x47FF;
    shift = 6 - exp;
    round = 1 << (shift - 1);
    for (i = 0; i < 13; i++) xmc[i] = (s16)((gsm_mult_r(((s32)xmc[i] << 13) - 0x7000, fac) + round) >> shift);
    memset(erp, 0, 40 * sizeof(s16));
    for (i = 0; i < 13; i++) erp[mc + 3 * i] = xmc[i];
}

/* Long-term synthesis: the history moves 40 back, then 40 new samples from
   erp and the gain bc times the history nc (the lag, kept while out of
   40..120) back. */
static void gsm_long_term(u8 *state, s16 nc, s16 bc, s16 *erp) {
    static const u16 qlb[4] = { 3277, 11469, 21299, 32767 };
    s16 *dp = (s16 *)state;
    s32 nr = *(s16 *)(state + 0x166), brp, k;
    if (nc >= 40 && nc <= 120) nr = nc;
    *(s16 *)(state + 0x166) = (s16)nr;
    brp = qlb[bc & 3];
    for (k = 0; k < 120; k++) dp[k] = dp[k + 40];
    for (k = 0; k < 40; k++) dp[120 + k] = (s16)(gsm_mult_r(dp[120 - nr + k], brp) + erp[k]);
}

/* Short-term synthesis filter over the 160 samples, with the reflection
   coefficients interpolated between the old and new frames' LARs over the
   first 40, then de-emphasis and the upscaling to 16 bits. */
static s32 gsm_lar_to_rp(s32 larp) {
    s32 neg = larp < 0, m = neg ? -larp : larp;
    if (m < 11059) m <<= 1;
    else if (m < 20070) m += 11059;
    else m = (m >> 2) + 26112;
    if (m > 0x7FFF) m = 0x7FFF;
    return (s16)(neg ? -m : m);
}
static void gsm_short_term(u8 *state, s16 *wt, s16 *out) {
    s32 *vs = (s32 *)(state + 0x140), v[8], msr = *(s16 *)(state + 0x164);
    s16 *larpp = (s16 *)(state + 0x168);
    const s16 *lnew = larpp + 8 * (*(s16 *)(state + 0x188) != 0);
    const s16 *lold = larpp + 8 * (*(s16 *)(state + 0x188) == 0);
    static const u8 starts[5] = { 0, 13, 27, 40, 160 };
    s32 stage, i, k;
    for (i = 0; i < 8; i++) v[i] = vs[i];
    for (stage = 0; stage < 4; stage++) {
        s32 rp[8];
        for (i = 0; i < 8; i++) {
            s32 n = lnew[i], o = lold[i], larp;
            switch (stage) {
                case 0: larp = (n >> 2) + (o >> 1) + (o >> 2); break;
                case 1: larp = (n >> 1) + (o >> 1); break;
                case 2: larp = (n >> 2) + (n >> 1) + (o >> 2); break;
                default: larp = n; break;
            }
            rp[i] = gsm_lar_to_rp(larp);
        }
        for (k = starts[stage]; k < starts[stage + 1]; k++) {
            s32 sri = wt[k], so;
            sri -= gsm_mult_r(v[7], rp[7]);
            for (i = 6; i >= 0; i--) {
                sri -= gsm_mult_r(v[i], rp[i]);
                v[i + 1] = v[i] + gsm_mult_r(rp[i], sri);
            }
            v[0] = sri;
            msr = sri + gsm_mult_r(0x6E14, msr);
            so = msr << 1;
            if (((so >> 15) + 1) >> 1) so = so < 0 ? -32768 : 32767;
            out[k] = (s16)(so & 0xFFF8);
        }
    }
    for (i = 0; i < 8; i++) vs[i] = v[i];
    *(s16 *)(state + 0x164) = (s16)msr;
}

#endif
