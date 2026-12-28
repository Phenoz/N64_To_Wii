/* Mounting the SD card as "sd:", shared by the game ports (plat_wii.c) and
   the launcher. fatInitDefault() is not enough on a real Wii: it gives up on
   some cards (below), and it reports success as soon as any device mounts. */
#include <fat.h>
#include <gccore.h>
#include <sdcard/wiisd_io.h>
#include <string.h>
#include <unistd.h>

#include "sdmount.h"

/* The SD card driver, wrapped. libogc's FAT layer (FatFs and its volume
   prober) only accepts a FAT32 volume whose boot sector has the type string
   "FAT32   " at offset 0x52, exactly. Some formatting tools leave the
   padding after "FAT32" as zeros; such a card is then taken for a partition
   table and nothing mounts, although every other program reads it. When a
   sector read is plainly a FAT32 boot sector with that string damaged, the
   copy in memory gets the standard string. Nothing is ever written back. */
static int fat32_label_fixes;

static void fix_fat32_label(unsigned char *b) {
    unsigned int bps = b[11] | (b[12] << 8), spc = b[13];
    if (b[510] != 0x55 || b[511] != 0xAA) return;
    if (b[0] != 0xEB && b[0] != 0xE9 && b[0] != 0xE8) return;
    if (bps < 512 || (bps & (bps - 1)) || spc == 0 || (spc & (spc - 1))) return;
    if ((b[14] | (b[15] << 8)) == 0 || b[16] < 1 || b[16] > 2) return; /* reserved sectors, FAT count */
    if ((b[17] | (b[18] << 8)) != 0 || (b[22] | (b[23] << 8)) != 0) return; /* FAT32: no root entries, FATSz16 0 */
    if (memcmp(b + 0x52, "FAT32", 5) != 0 || memcmp(b + 0x52, "FAT32   ", 8) == 0) return;
    memcpy(b + 0x52, "FAT32   ", 8);
    fat32_label_fixes++;
}

static bool sdfix_read(sec_t sector, sec_t count, void *buffer) {
    sec_t i;
    if (!__io_wiisd.readSectors(sector, count, buffer)) return false;
    for (i = 0; i < count; i++) fix_fat32_label((unsigned char *)buffer + i * 512);
    return true;
}
static DISC_INTERFACE sdfix;

int sdmount_label_fixes(void) { return fat32_label_fixes; }

int sdmount_sd(int *started, int *inserted, int *tries) {
    int ok = 0, t, s = 0, in = 0;
    sdfix = __io_wiisd;
    sdfix.readSectors = sdfix_read;
    for (t = 0; t < 10 && !ok; t++) {
        /* Some SDHC/SDXC cards fail libogc's first initialisation, and on a
           real Wii the slot can take a moment to answer after the program
           starts; a full driver shutdown before each retry resets the card. */
        if (t > 0) {
            __io_wiisd.shutdown();
            usleep(200000);
        }
        s = __io_wiisd.startup();
        in = __io_wiisd.isInserted();
        if (s && in) ok = fatMountSimple("sd", &sdfix);
    }
    if (!ok && s && in) {
        /* Fall back to the volume manager with single-sector reads. */
        if (dvmProbeMountDiscIface("sd", &sdfix, 8, 1) != 0) ok = 2;
    }
    if (started) *started = s;
    if (inserted) *inserted = in;
    if (tries) *tries = t;
    return ok;
}
