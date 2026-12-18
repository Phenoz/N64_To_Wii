/* Pilotwings 64: C versions of what the decomp keeps as handwritten MIPS
   assembly in its kernel segment (asm/kernel/decompress_mio0.s and the data
   in asm/data/4D4F0.data.s). Compiled and placed like the game's own code. */
#include <ultra64.h>

/* asm/data/4D4F0.data.s */
s32 D_8024C540[4] = { 0x10, 0x10, 0x20, 0 };

/* Reads the CPU's count register and sets it to `value` (mfc0/mtc0 $9). */
u32 func_80231A10(u32 value) {
    extern u32 osGetCount(void);
    (void)value; /* the Wii's time base is not the game's to set */
    return osGetCount();
}

void func_80231A1C(void) {
}

/* MIO0 decompression. The header: "MIO0", the decompressed size, then the
   offsets (from the start) of the back-reference stream and of the literal
   bytes; the flag bits follow it, one 32-bit word at a time, most
   significant bit first: 1 copies a literal byte, 0 a back-reference
   (16 bits: length - 3 in the top 4, distance - 1 in the low 12). */
void mio0_decompress(void *src, u8 *dst) {
    const u8 *s = src;
    u32 size = ((u32)s[4] << 24) | ((u32)s[5] << 16) | ((u32)s[6] << 8) | s[7];
    const u8 *refs = s + (((u32)s[8] << 24) | ((u32)s[9] << 16) | ((u32)s[10] << 8) | s[11]);
    const u8 *lits = s + (((u32)s[12] << 24) | ((u32)s[13] << 16) | ((u32)s[14] << 8) | s[15]);
    const u8 *flags = s + 16;
    u8 *end = dst + size;
    u32 bits = 0;
    int left = 0;

    while (dst != end) {
        if (left == 0) {
            bits = ((u32)flags[0] << 24) | ((u32)flags[1] << 16) | ((u32)flags[2] << 8) | flags[3];
            flags += 4;
            left = 32;
        }
        if (bits & 0x80000000u) {
            *dst++ = *lits++;
        } else {
            u32 v = ((u32)refs[0] << 8) | refs[1];
            u32 n = (v >> 12) + 3;
            const u8 *from = dst - (v & 0xFFF) - 1;
            refs += 2;
            while (n--) *dst++ = *from++;
        }
        bits <<= 1;
        left--;
    }
}
