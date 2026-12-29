/* Mounting the SD card as "sd:" (sdmount.c). */
#ifndef N64RT_SDMOUNT_H
#define N64RT_SDMOUNT_H

/* Returns 0 if it could not be mounted, 1 if it was, 2 if only with
   single-sector reads. `started`, `inserted`, `tries` (may be NULL) report the
   driver's state for an error message. */
int sdmount_sd(int *started, int *inserted, int *tries);
/* How many FAT32 boot sectors had their type string repaired in memory. */
int sdmount_label_fixes(void);

#endif
