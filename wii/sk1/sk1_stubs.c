/* Snowboard Kids: pieces of the port that are not implemented yet, or that
   only exist so the game links. Each is listed here so what is missing stays
   visible. */
#include <ultra64.h>

#include "plat.h"

/* ---- RSP microcode: only its identity matters --------------------
   Tasks point at these to say which microcode they are for. The game's
   graphics task names the F3DLX text by a second label at the same address
   (gF3dlxMicrocodeText), which must stay the same symbol for the runtime to
   recognise the task as F3DEX 1.x. */
long long int rspbootTextStart[1], rspbootTextEnd[1];
long long int aspMainTextStart[1], aspMainTextEnd[1], aspMainDataStart[1], aspMainDataEnd[1];
long long int gspF3DLX_fifoTextStart[1], gspF3DLX_fifoTextEnd[1];
long long int gspF3DLX_fifoDataStart[1], gspF3DLX_fifoDataEnd[1];
extern long long int gF3dlxMicrocodeText[1] __attribute__((alias("gspF3DLX_fifoTextStart")));

/* ---- Libraries the runtime does not otherwise supply ---------------- */

/* IDO's 64-bit multiply helper, which the decomp calls by name. */
s64 __ll_mul(s64 a, s64 b) { return a * b; }

/* Debug printing to the development board: nothing to print to. */
void rmonPrintf(const char *fmt, ...) { (void)fmt; }

/* Rumble Pak: absent, as in the rest of the runtime. (The Controller Pak is
   libultra's own code over n64rt/contpak.c.) */
#undef osMotorStart
#undef osMotorStop
s32 osMotorStart(OSPfs *pfs) { (void)pfs; return PFS_ERR_NOPACK; }
s32 osMotorStop(OSPfs *pfs) { (void)pfs; return PFS_ERR_NOPACK; }

/* Wii options this game offers in the settings menu (its decomp patch reads
   them): smooth split screen and far draw distance. */
const int n64rt_game_options = N64RT_OPT_SMOOTH_SPLIT | N64RT_OPT_FAR_DRAW;
