/* Pilotwings 64: pieces of the port that are not implemented yet, or that
   only exist so the game links. Each is listed here so what is missing stays
   visible. */
#include <ultra64.h>

#include "plat.h"

/* ---- RSP microcode: only its identity matters --------------------
   Tasks point at these to say which microcode they are for. The game's
   graphics tasks use Fast3D (the runtime translates its display lists). */
long long int rspbootTextStart[1], rspbootTextEnd[1];
long long int aspMainTextStart[1], aspMainTextEnd[1], aspMainDataStart[1], aspMainDataEnd[1];
long long int gspFast3DTextStart[1], gspFast3DTextEnd[1], gspFast3DDataStart[1], gspFast3DDataEnd[1];
long long int gspF3DEX_fifoTextStart[1], gspF3DEX_fifoTextEnd[1];
long long int gspF3DEX_fifoDataStart[1], gspF3DEX_fifoDataEnd[1];

/* The render thread waits for a CPU fault (a debug screen); none comes. */
OSThread *__osGetCurrFaultedThread(void) {
    static OSThread none;
    return &none;
}

const int n64rt_game_options = 0;
