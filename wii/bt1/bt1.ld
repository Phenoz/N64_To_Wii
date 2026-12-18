/* BattleTanx: names below the N64 image (libultra's boot variables in N64
   low memory, which on the Wii is the system's), and the graphics microcode.
   gen_syms.py leaves names below 0x80071000 to this file. */
PROVIDE(D_80000300 = osTvType);
PROVIDE(D_8000030C = osResetType);
PROVIDE(D_80000318 = osMemSize);

/* The graphics task's ucode is F3DEX 1.21's text, straight after the RSP
   boot code (initialize_runtime_buffers: codeEnd = &D_8010E230). */
gspF3DEX_fifoTextStart = 0x8010E230;
