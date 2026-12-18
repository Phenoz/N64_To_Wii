/* Rugrats: names below 0x80003400 (libultra's boot variables in N64 low
   memory, which on the Wii is the system's). gen_syms.py leaves them here. */
PROVIDE(D_80000300 = osTvType);
PROVIDE(D_8000030C = osResetType);
PROVIDE(D_80000318 = osMemSize);

/* The graphics task's ucode is F3DEX 1.23's text (submit_frame_gfx_task:
   t->ucode = D_800368C0, straight after the RSP boot code). */
gspF3DEX_fifoTextStart = 0x800368C0;
