/* Tony Hawk's Pro Skater: names below the N64 image (the boot segment's
   variables, in N64 low memory, which on the Wii is the system's).
   gen_syms.py leaves names below 0x80016AC0 to this file. */
PROVIDE(D_80000300 = osTvType);
PROVIDE(D_80000318 = osMemSize);
/* The boot segment's constructor list: empty (start == end). */
PROVIDE(D_80000870 = thps_no_ctors);
PROVIDE(D_80000870_end = thps_no_ctors);
/* libultra's video modes (osViModeTable, 0x50 bytes each): the table, and
   the four modes the game names: NTSC LAN1 (2) and HPF1 (9), MPAL LAN1 (30)
   and HPF1 (37). */
PROVIDE(D_800121F0 = osViModeTable);
PROVIDE(D_80012290 = osViModeTable + 2 * 0x50);
PROVIDE(D_800124C0 = osViModeTable + 9 * 0x50);
PROVIDE(D_80012B50 = osViModeTable + 30 * 0x50);
PROVIDE(D_80012D80 = osViModeTable + 37 * 0x50);
/* n_audio helpers in the boot segment, under ultralib's names. */
PROVIDE(init_lpfilter = _init_lpfilter);
/* The graphics microcode (F3DEX2.NoN, in the image): only its address is
   stored in the task; the runtime's default is F3DEX2. */
PROVIDE(gspF3DEX2_NoN_fifoTextStart = 0x80098970);
