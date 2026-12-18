/* ROM pointer fix-ups: see gen_rom_fixups.py in the game's build folder. */
#ifndef N64RT_ROMFIX_H
#define N64RT_ROMFIX_H

typedef struct {
    unsigned int romOffset; /* where in the ROM image the pointer is stored */
    unsigned int n64Value;  /* what an unmodified ROM holds there */
    char *target;           /* what it must point at in this build */
} N64RtRomFixup;

/* Provided per game (generated). */
extern const N64RtRomFixup n64rt_rom_fixups[];
extern const unsigned int n64rt_rom_fixup_count;

#endif
