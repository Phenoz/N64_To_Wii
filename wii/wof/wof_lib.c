/* Wheel of Fortune: the library functions the game's C calls by address
   (func_<vram>), under those names with libultra's own parameter types.

   The decomp declares each callee in each file as the MIPS code passed its
   arguments, and o32 passes a float that follows an integer in an integer
   register: `func_8003BEA8(f32 (*)[4], s32, s32, s32)` for guRotateRPYF.
   With the true definitions here, the shared tools convert those calls
   (wii/bt2/gen_float_wrappers.py for declarations, wii/tools/cast_calls.py
   for casts and declarations with no parameters), and gen_syms.py gives each
   address a branch to its function. Names: wii/tools/libultra_names.py
   against other games' code, the donor file each unit came from
   (MATCHED.tsv), and the calls (NOTES.md). The functions are the runtime's
   or built from the decomp (units.py). */
#include <ultra64.h>
#include <libaudio.h>
#include <sched.h>

/* Audio interface (the runtime's mixer). */
u32 func_80038748(void) { return osAiGetLength(); }
s32 func_80038758(u32 frequency) { return osAiSetFrequency(frequency); }
s32 func_800388B8(void *buf, u32 size) { return osAiSetNextBuffer(buf, size); }
Acmd *func_80039980(Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen) {
    return alAudioFrame(cmdList, cmdLen, outBuf, outLen);
}

/* The audio library's globals and heap (the runtime's). */
void func_8003A538(ALLink *element) { alUnlink(element); }
void func_8003A568(ALLink *element, ALLink *after) { alLink(element, after); }
void func_8003A58C(ALGlobals *g) { alClose(g); }
extern void wof_set_al_globals(ALGlobals *g);
void func_8003A5C4(ALGlobals *g, ALSynConfig *c) {
    wof_set_al_globals(g);
    alInit(g, c);
}
void func_8003A5F8(ALHeap *hp, u8 *base, s32 len) { alHeapInit(hp, base, len); }
void *func_8003A638(u8 *file, s32 line, ALHeap *hp, s32 num, s32 size) {
    return alHeapDBAlloc(file, line, hp, num, size);
}

/* The sound player (built from the decomp). */
void func_800396B8(ALSndPlayer *sndp, f32 pitch) { alSndpSetPitch(sndp, pitch); }
void func_80039718(ALSndPlayer *sndp, s16 vol) { alSndpSetVol(sndp, vol); }
void func_80039778(ALSndPlayer *sndp, ALPan pan) { alSndpSetPan(sndp, pan); }
void func_800397D8(ALSndPlayer *sndp, u8 mix) { alSndpSetFXMix(sndp, mix); }
void func_8003CDE8(ALSndPlayer *sndp) { alSndpStop(sndp); }
s32 func_8003CE38(ALSndPlayer *sndp) { return alSndpGetState(sndp); }
ALSndId func_80049EB8(ALSndPlayer *sndp, ALSound *sound) { return alSndpAllocate(sndp, sound); }
void func_80049F58(ALSndPlayer *sndp, ALSndId id) { alSndpDeallocate(sndp, id); }
void func_80049FA8(ALSndPlayer *sndp, ALSndId id) { alSndpSetSound(sndp, id); }
void func_80049FC8(ALSndPlayer *sndp) { alSndpPlay(sndp); }
void func_8004AABC(ALSndPlayer *sndp, ALSndpConfig *c) { alSndpNew(sndp, c); }

/* The compressed-sequence player, sequences and banks (built). */
void func_8003B378(ALCSPlayer *seqp) { alCSPPlay(seqp); }
void func_8003B3A8(ALCSPlayer *seqp, ALBank *b) { alCSPSetBank(seqp, b); }
void func_80041188(ALCSPlayer *seqp, ALCSeq *seq) { alCSPSetSeq(seqp, seq); }
void func_800411C8(ALCSPlayer *seqp) { alCSPStop(seqp); }
void func_800422B8(ALCSPlayer *seqp, ALSeqpConfig *c) { alCSPNew(seqp, c); }
void func_8003B944(ALCSeq *seq, u8 *ptr) { alCSeqNew(seq, ptr); }
void func_8003EA1C(ALBankFile *file, u8 *table) { alBnkfNew(file, table); }

/* The gu maths (built). */
void func_8003BEA8(float mf[4][4], float r, float p, float h) { guRotateRPYF(mf, r, p, h); }
void func_8003BFF4(Mtx *m, float r, float p, float h) { guRotateRPY(m, r, p, h); }
void func_8003C048(float mf[4][4], float x, float y, float z) { guScaleF(mf, x, y, z); }
void func_8003C09C(Mtx *m, float x, float y, float z) { guScale(m, x, y, z); }
void func_8003C2A8(float mf[4][4], float x, float y, float z) { guTranslateF(mf, x, y, z); }
void func_8003C2F0(Mtx *m, float x, float y, float z) { guTranslate(m, x, y, z); }
s32 func_8003CE58(void) { return guRandom(); }
void func_8003E248(Mtx *m, u16 *perspNorm, float fovy, float aspect, float near, float far, float scale) {
    guPerspective(m, perspNorm, fovy, aspect, near, far, scale);
}
void func_80041018(float mf[4][4], float nf[4][4], float res[4][4]) { guMtxCatF(mf, nf, res); }
void func_8004A460(Mtx *m, float xEye, float yEye, float zEye, float xAt, float yAt, float zAt, float xUp, float yUp,
                   float zUp) {
    guLookAt(m, xEye, yEye, zEye, xAt, yAt, zAt, xUp, yUp, zUp);
}

/* The SDK scheduler (built). */
OSMesgQueue *func_800491A8(OSSched *sc) { return osScGetCmdQ(sc); }
void func_80049238(OSSched *sc, OSScClient *c, OSMesgQueue *msgQ) { osScAddClient(sc, c, msgQ); }
void func_80049288(OSSched *sc, void *stack, OSPri priority, u8 mode, u8 numFields) {
    osCreateScheduler(sc, stack, priority, mode, numFields);
}

/* The OS (the runtime's). */
void func_80044E38(void) { osInitialize(); }
void func_8003E6C8(OSThread *t, OSId id, void (*entry)(void *), void *arg, void *sp, OSPri pri) {
    osCreateThread(t, id, entry, arg, sp, pri);
}
void func_800447D8(OSThread *t) { osStartThread(t); }
void func_80045498(OSMesgQueue *mq, OSMesg *msg, s32 count) { osCreateMesgQueue(mq, msg, count); }
s32 func_8003E318(OSMesgQueue *mq, OSMesg *msg, s32 flag) { return osRecvMesg(mq, msg, flag); }
s32 func_8003E4B8(OSMesgQueue *mq, OSMesg msg, s32 flag) { return osSendMesg(mq, msg, flag); }
void func_8003E608(OSEvent e, OSMesgQueue *mq, OSMesg m) { osSetEventMesg(e, mq, m); }
OSTime func_80044988(void) { return osGetTime(); }
u32 func_8003FF78(void *addr) { return osVirtualToPhysical(addr); }
void func_8004B198(u32 func) { osViSetSpecialFeatures(func); }
s32 func_80045628(OSIoMesg *mb, s32 pri, s32 direction, u32 devAddr, void *vAddr, u32 nbytes, OSMesgQueue *mq) {
    return osPiStartDma(mb, pri, direction, devAddr, vAddr, nbytes, mq);
}
/* osPiGetStatus: the runtime's cartridge reads finish at once. */
s32 func_8003E2A8(void) { return 0; }

/* Controllers, the Controller Pak (2.0's osPfsInit: osPfsInitPak) and the
   Rumble Pak. */
s32 func_80048458(OSMesgQueue *mq, u8 *bitpattern, OSContStatus *status) { return osContInit(mq, bitpattern, status); }
s32 func_800481F8(OSMesgQueue *mq) { return osContStartReadData(mq); }
void func_800482BC(OSContPad *pad) { osContGetReadData(pad); }
s32 func_80046808(OSMesgQueue *mq, OSPfs *pfs, int channel) { return osPfsInitPak(mq, pfs, channel); }
s32 func_8003A368(OSMesgQueue *mq, OSPfs *pfs, int channel) { return osMotorInit(mq, pfs, channel); }
/* osMotorStart and osMotorStop: ultralib's macros for __osMotorAccess. */
s32 func_8003A080(OSPfs *pfs) { return osMotorStart(pfs); }
s32 func_80039F18(OSPfs *pfs) { return osMotorStop(pfs); }

/* The caches (assembly in the decomp; nothing to do on the Wii's side of
   the runtime's ROM reads). */
void func_8003CC18(void *addr, s32 size) { osInvalDCache(addr, size); }
void func_8003CCC8(void *addr, s32 size) { osInvalICache(addr, size); }
void func_800453B8(void *addr, s32 size) { osWritebackDCache(addr, size); }
