/* Snowboard Kids 2: pieces of the port that are not implemented yet. Each is
   listed here so the game links and what is missing stays visible. */
#include <ultra64.h>
#include <libaudio.h>

#include "plat.h"

/* ---- audio ---------------------------------------------------------
   The synthesizer is wii/n64rt/audio_naudio.c (classic API). The game's
   libmus has its own reverb set-up on top of alInit(); that part is not
   reproduced: the mixer's built-in reverb is used whatever effect is chosen. */
void CustomInit(ALGlobals *g, ALSynConfig *c) { alInit(g, c); }
extern void n64rt_audio_fx_type(int type);
int ChangeCustomEffect(s32 type) { /* libmus's list: libultra's, by their types */
    if (type >= 6) return 1;
    n64rt_audio_fx_type(type);
    return 0;
}

/* ---- RSP microcode: only its identity matters --------------------
   Tasks point at these to say which microcode they are for. */
long long int rspbootTextStart[1], rspbootTextEnd[1];
long long int aspMainTextStart[1], aspMainDataStart[1];
long long int gspF3DEX2_fifoTextStart[1], gspF3DEX2_fifoDataStart[1];
long long int gspS2DEX_fifoTextStart[1], gspS2DEX_fifoDataStart[1];

/* Quiet NaN returned by libultra's sinf/cosf for non-finite input. */
const union { u32 i; float f; } sk2_qnan __asm__("__libm_qnan_f") = { 0x7F810000 };

/* Wii options this game offers in the settings menu (its decomp patch reads
   them): smooth split screen and far draw distance. */
const int n64rt_game_options = N64RT_OPT_SMOOTH_SPLIT | N64RT_OPT_FAR_DRAW;
