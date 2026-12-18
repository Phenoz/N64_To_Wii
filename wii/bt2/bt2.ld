/* Global Assault: names below the N64 image (libultra's boot variables in
   N64 low memory, which on the Wii is the system's), and the microcodes.
   gen_syms.py leaves names below 0x80071000 to this file. */
PROVIDE(D_80000300 = osTvType);
PROVIDE(D_8000030C = osResetType);
PROVIDE(D_80000318 = osMemSize);

/* The graphics microcode (F3DEX2, "F3DEX fifo 2.07"): renamed from the
   decomp's gspF3DEX_fifo* (Makefile), so that the runtime's F3DEX 1.x check
   does not match it. The runtime's default is F3DEX2. */
bt2_ucode_text = 0x800F8E80;
bt2_ucode_data = 0x80125EC0;

/* n_audio's voice calls, which libmus and the game make by address: the
   runtime's synthesizer has them by name (the decomp's files are named by
   address and function: 80101D90_n_synaddplayer.c ...). */
PROVIDE(func_80101D90 = n_alSynAddPlayer);
PROVIDE(func_80101DE0 = n_alSynAllocVoice);
PROVIDE(func_80101FD0 = n_alSynSetFXMix);
PROVIDE(func_80102070 = n_alSynSetPan);
PROVIDE(func_80102100 = n_alSynSetPitch);
PROVIDE(func_80102190 = n_alSynSetVol);
PROVIDE(func_80102240 = n_alSynStartVoice);
PROVIDE(func_801022D0 = n_alSynStopVoice);
PROVIDE(func_801025C0 = n_alAudioFrame);
/* libultra's internal names with their address appended (LDSYM renames). */
PROVIDE(__osSiGetAccess_8010FBB0 = __osSiGetAccess);
PROVIDE(__osSiRelAccess_8010FBF4 = __osSiRelAccess);
/* The audio microcode's data: only stored in the audio task, which the
   runtime does not run as RSP code; the decomp has no address for it. */
PROVIDE(n_aspMainDataStart = 0);
