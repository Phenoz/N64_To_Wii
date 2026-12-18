/* Banjo-Kazooie: C for the decomp's hand-written MIPS assembly
   (asm/core1/bkmemops64.s, bkgetsr.s, code_1E820.s). */
#include <ultra64.h>

/* 8 bytes at a time; len is a multiple of 8 (bkmemops64.s). */
void bkmemcpy64(void *dst, void *src, s32 len) {
    u64 *d = dst, *s = src;
    u32 n = (u32)len >> 3;
    while (n--) *d++ = *s++;
}

/* value is a 32-bit register stored as 64 bits (sd): sign-extended. */
void bkmemset64(void *dst, s32 value, s32 len) {
    u64 *d = dst;
    u32 n = (u32)len >> 3;
    while (n--) *d++ = (u64)(s64)value;
}

/* The CPU status register, read to see whether interrupts are on
   (code_8C50.c): they are, as far as the game is concerned. */
u32 bkGetSR(void) { return 0x2000FF01; }

/* The game's 64-bit random generator (code_1E820.s). One step of the shift
   register on a 64-bit seed; returns its low 32 bits. */
static u64 bk_rand_step(u64 r) {
    u64 a2 = (r << 63) >> 31;     /* dsll32 31; dsrl 31: bit 0 to bit 32 */
    u64 a1 = (r << 31) >> 32;     /* dsll 31; dsrl32 0 */
    u64 a0 = (r << 44) >> 32;     /* dsll32 12; dsrl32 0 */
    u64 t = (a2 | a1) ^ a0;
    return ((t >> 20) & 0xFFF) ^ t;
}

extern u64 D_80276E70;

s32 func_8025C240(void) {
    D_80276E70 = bk_rand_step(D_80276E70);
    return (s32)(u32)D_80276E70;
}

void func_8025C288(s32 seed) {
    D_80276E70 = (u64)(s64)seed + 1;
}

s32 func_8025C29C(u64 *seed) {
    *seed = bk_rand_step(*seed);
    return (s32)(u32)*seed;
}
