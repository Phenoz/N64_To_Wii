/* Donald Duck: names the N64 link gave addresses the Wii uses otherwise.
   libultra's boot variables (N64 low memory, the system's on the Wii): */
PROVIDE(gTvType = osTvType);
PROVIDE(gInstalledMemory = osMemSize);
PROVIDE(gCartBase = ddgq_cart_base);
PROVIDE(gResetType = ddgq_reset_type);
PROVIDE(gNmiBuffer = ddgq_nmi_buffer);

/* The display lists of segment 1, which the game reads from the ROM. */
PROVIDE(gSegmentOneList = 0x01000000);

/* The graphics task's microcode is F3DEX 1.23 (F3DEX.NoN; the decomp's
   matching/rsp/graphics): the runtime tells it by this address (gRspCode). */
gspF3DEX_fifoTextStart = 0x80018D20;

/* contpak.c formats a new pak with libultra's checksums: the game's own
   copies. */
PROVIDE(__osIdCheckSum = os_pfs_id_sum);
PROVIDE(__osSumcalc = os_pfs_sum);
