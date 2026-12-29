/* Scooby-Doo: names the N64 link gave addresses the Wii uses otherwise.
   libultra's boot variables (N64 low memory, the system's on the Wii): */
PROVIDE(gVideoStandard = osTvType);

/* contpak.c formats a new pak with libultra's checksums: the game's own
   copies. */
PROVIDE(__osIdCheckSum = pfs_id_checksum);
PROVIDE(__osSumcalc = pfs_sum);
