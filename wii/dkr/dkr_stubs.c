/* Diddy Kong Racing: what the Wii build supplies in place of N64-only code. */
#include "types.h"
#include "PR/os.h"
#include "plat.h"

/* Microcode: the runtime translates the display and audio lists itself, so
   these only need to exist (the game passes their addresses in its tasks). */
u64 rspbootTextStart[1], rspbootTextEnd[1];
u64 aspMainTextStart[1], aspMainTextEnd[1], aspMainDataStart[1], aspMainDataEnd[1];
u64 rspF3DDKRXbusStart[1], rspF3DDKRXbusEnd[1], rspF3DDKRDataXbusStart[1], rspF3DDKRDataXbusEnd[1];
u64 rspF3DDKRFifoStart[1], rspF3DDKRFifoEnd[1], rspF3DDKRDataFifoStart[1], rspF3DDKRDataFifoEnd[1];
u64 rspF3DDKRDramStart[1], rspF3DDKRDramEnd[1];

/* Interrupts off, as on the N64: the game's threads are platform threads,
   switched on the platform's interrupts (a retrace or audio interrupt wakes a
   higher-priority thread at any instruction), so the game's critical sections
   need them off (shim_libultra.c, osSetIntMask). */
u32 __osDisableInt(void) { return plat_lock(); }
void __osRestoreInt(u32 mask) { plat_unlock(mask); }

/* Used by the crash screen's thread list (thread0_epc.c). */
OSThread *__osGetActiveQueue(void) {
    return NULL;
}

/* The RDP and RSP status registers: the game writes them only on its way
   into the crash screen, and reads them in an unused function. */
u32 osDpGetStatus(void) {
    return 0;
}
void osDpSetStatus(u32 status) {
    (void) status;
}
s32 osDpSetNextBuffer(void *buf, u64 size) {
    (void) buf;
    (void) size;
    return 0;
}
void __osSpSetStatus(u32 status) {
    (void) status;
}

/* osMotorStart and osMotorStop: the runtime's (the Rumble Pak). */

/* The game's debug output. */
void rmonPrintf(const char *fmt, ...) {
    (void) fmt;
}

/* Rare's additions to the synthesizer (libultra/src/audio/mips1): the audio
   options' stereo, mono and headphones, and the effects switch. The runtime's
   synthesizer has one reverb for both effect buses, so moving a voice between
   them (func_80065A80) changes nothing. */
s32 gStereoPanMode;
void set_stereo_pan_mode(s32 panMode) {
    gStereoPanMode = panMode;
    n64rt_audio_pan_mode = panMode;
}
void alFxReverbSet(u8 setting) {
    n64rt_audio_fx = setting != 0;
}
void func_80065A80(void *synth, void *pvoice, s16 bus) {
    (void) synth;
    (void) pvoice;
    (void) bus;
}
