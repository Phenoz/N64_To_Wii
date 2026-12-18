/* Tony Hawk's Pro Skater on the n64rt runtime: the N64 image, the branches
   that make N64 function addresses callable, and the boot segment's few
   pieces the game uses (NOTES.md). The same scheme as BattleTanx
   (wii/bt1/NOTES.md). */
#include <ultra64.h>
#include <string.h>
#include "plat.h"
#include "rnc.h"

static void sync_code(u32 lo, u32 hi) {
    u32 a;
    for (a = lo & ~31u; a < hi; a += 32) __asm__ volatile("dcbst 0,%0\n\tsync\n\ticbi 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync\n\tisync" : : : "memory");
}

/* The game image: 14 ERZ chunks of 64 KB from the table at ROM 0x13B14,
   unpacked to 0x80016AC0 (rodata, code, data), then the BSS the boot clears
   (to 0x800FC8C5) and the game's heap to the end of 4 MB. */
#define IMAGE_LO 0x80016AC0u
#define IMAGE_HI 0x80400000u
#define ROM_ASSET_BASE 0x13B10u
#define ROM_CHUNKS 0x13B14u
#define CHUNK_TABLE 0x803C0000u

/* Boot segment variables the game reads (N64 low memory, the Wii's own):
   the asset base the boot reads from ROM 0x13B10, and the message count of
   the boot's PRE-NMI queue (0x80011C10 + 8: the reset button, never pressed
   here). */
u32 thps_asset_base __asm__("D_80011C2C");
s32 thps_prenmi_count __asm__("D_80011C18") = 0;
/* An empty constructor list (the boot segment's, start == end). */
u32 thps_no_ctors[1];

/* decomp-wii.patch: the COP2 latch the PlayStation leftovers read and write,
   and what the 3D text's callers leave in $fp (open, NOTES.md). */
s32 thps_cop2_latch;
u32 thps_caller_fp;

extern const struct { unsigned int n64; void *wii; } n64rt_trampolines[];

/* The game's entry (0x800C0480, thps_main in the decomp's symbol list), which
   the decomp has no C for (functions.csv skips it: func_800C03CC's size runs
   up to it): written from the ROM's code. It constructs the game's main
   object in place at 0x800F56C8 (1480 bytes), gives it its vtable and starts
   its thread. */
extern void func_800A0124(void);
extern s32 func_8009E358(s32 size, s32 at);
extern u8 *func_8009FF00(u8 *obj);
extern void func_800C038C(u8 *obj);
extern u8 D_800F56C8[];
extern u8 *D_800F6260;
extern u8 D_80022178[];
void thps_game_entry(void) __asm__("func_800C0480");
void thps_game_entry(void) {
    u8 *obj;
    func_800A0124();
    D_800F6260 = D_800F56C8;
    obj = (u8 *)func_8009E358(1480, (s32)D_800F56C8);
    func_8009FF00(obj);
    *(u8 **)(obj + 0x1C4) = D_80022178;
    func_800C038C(D_800F6260);
}

static u32 rom32(u32 off) {
    const unsigned char *p = plat_rom + off;
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

void thps_entry(void *arg) {
    u32 i, n, dst = IMAGE_LO, count;
    (void)arg;
    memset((void *)IMAGE_LO, 0, IMAGE_HI - IMAGE_LO);
    count = rom32(ROM_CHUNKS);
    for (i = 0; i < count; i++) {
        u32 o = ROM_CHUNKS + rom32(ROM_CHUNKS + 4 + i * 4);
        u32 size = rom32(ROM_CHUNKS + 8 + i * 4) - rom32(ROM_CHUNKS + 4 + i * 4);
        if (Rnc_IsStream(plat_rom + o, plat_rom_size - o)) {
            int64_t r = Rnc_Unpack(plat_rom + o, plat_rom_size - o, (uint8_t *)dst, IMAGE_HI - dst, 1);
            if (r < 0) plat_fatal("thps: image chunk %u at ROM 0x%x: %s", (unsigned)i, (unsigned)o, Rnc_ErrorString(r));
        } else {
            memcpy((void *)dst, plat_rom + o, size);
        }
        dst += 0x10000;
    }
    thps_asset_base = rom32(ROM_ASSET_BASE);
    /* The boot also leaves the chunk table at 0x803C0000. */
    memcpy((void *)CHUNK_TABLE, plat_rom + ROM_CHUNKS, count * 4 + 8);
    for (n = 0; n64rt_trampolines[n].n64 != 0; n++) {
        u32 *at = (u32 *)n64rt_trampolines[n].n64;
        s32 d = (s32)((u32)n64rt_trampolines[n].wii - n64rt_trampolines[n].n64);
        *at = 0x48000000u | ((u32)d & 0x03FFFFFCu);
    }
    sync_code(IMAGE_LO, IMAGE_HI);
    plat_log("thps: N64 image unpacked (%u chunks), %u function addresses branch to the Wii build", (unsigned)count,
             (unsigned)n);
    osViBlack(1);
    osAiSetFrequency(22050);
    thps_game_entry(); /* returns: the runtime parks this thread */
}

/* The boot's loader (0x80000B08): an ERZ block (RNC methods 1 and 2) is
   unpacked, anything else copied (size bytes). Returns 1, or 0 for an empty
   copy. */
s32 thps_unpack(const u8 *src, u8 *dst, u32 size) {
    if (Rnc_IsStream(src, 0x7FFFFFFF)) {
        int64_t r = Rnc_Unpack(src, 0x7FFFFFFF, dst, 0x7FFFFFFF, 0);
        if (r < 0) plat_log("thps: ERZ block at %p: %s", (const void *)src, Rnc_ErrorString(r));
        return 1;
    }
    if (size == 0) return 0;
    memmove(dst, src, size);
    return 1;
}

/* An empty debug print in the boot segment (0x8001062C). */
void thps_debug_print(const char *fmt, void *arg) { (void)fmt; (void)arg; }

/* The test clock is a retrace count, as for BattleTanx (game.conf). */
const int n64rt_count_steps_at_poll = 1;
/* With a Nunchuk the game is played on A, B, C and Z, not the Remote's d-pad
   (plat.h). */
const int n64rt_game_options = N64RT_OPT_NUNCHUK_C_PLAY;

/* The MIPS FPU's control register: the game sets its rounding and
   exception bits; the Wii's FPU keeps its own (round to nearest). */
u32 __osSetFpcCsr(u32 value) { (void)value; return 0x01000800u; }
u32 __osGetFpcCsr(void) { return 0x01000800u; }
/* The RSP's PC before a task: the runtime runs tasks itself. */
void __osSpSetPc(u32 pc) { (void)pc; }
/* The VI's horizontal scale: the runtime scales the frame to the screen. */
void osViSetXScale(f32 value) { (void)value; }
/* libultra's quiet NaN (its maths data), returned by the gu sinf/cosf. */
union { u32 bits; float f; } const thps_qnan __asm__("__libm_qnan_f") = { 0x7F810000u };

/* libultra's sprintf (0x800057E4), on the C library's, with a check: a
   format that is not a pointer is logged with its caller and skipped. This
   file is compiled with ultralib's headers, whose <stdarg.h> is the MIPS one
   (a char * list): the compiler's own va_list is used by name, as newlib's
   vsprintf takes it. */
int vsprintf(char *, const char *, __builtin_va_list);
int thps_sprintf(char *buf, const char *fmt, ...) {
    __builtin_va_list ap;
    int r;
    if ((u32)fmt < 0x80000000u || (u32)fmt >= 0x81800000u) {
        static int n;
        if (n++ < 8) plat_log("thps: sprintf format %p from %p", (const void *)fmt, __builtin_return_address(0));
        buf[0] = 0;
        return 0;
    }
#ifdef THPS_TRACE_SPRINTF
    {
        static const void *seen[64];
        static int ns;
        const void *ra = __builtin_return_address(0);
        int k;
        for (k = 0; k < ns && seen[k] != ra; k++) ;
        if (k == ns && ns < 64) { seen[ns++] = ra; plat_log("thps: sprintf \"%.40s\" from %p", fmt, ra); }
    }
#endif
    __builtin_va_start(ap, fmt);
    r = vsprintf(buf, fmt, ap);
    __builtin_va_end(ap);
    return r;
}
