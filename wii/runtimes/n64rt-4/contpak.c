/* Controller Pak (the N64 memory card) for libultra games.

   The game links libultra's own Controller Pak file system from its decomp
   (contpfs.c, pfs*.c: osPfsInitPak, osPfsAllocateFile, osPfsReadWriteFile...).
   This file replaces only the layer under it, the one that talked to the pak
   through the controller: 32-byte block reads and writes, and whether a pak
   is plugged in. The blocks live in a 32 KB image, the same raw layout as an
   emulator's .mpk file, kept on the SD card next to the ROM (sk1.z64 ->
   sk1.mpk). A missing image starts as a freshly formatted pak.

   Writes are collected and written to the card half a second after the game
   stops writing (n64rt_pak_flush, from the retrace loop), so a save does not
   open the file once per block. */

#include <ultra64.h>
#include "PRinternal/controller.h"

#include "plat.h"

int n64rt_contpak_linked = 1; /* for the settings menu and plat_rumble_present */

/* Not in every version of os_pfs.h (ultralib's lacks it). */
#ifndef PFS_ID_DEVICE_ID_BIT
#define PFS_ID_DEVICE_ID_BIT 1
#endif

#define PAK_BYTES 0x8000
#define PAK_BLOCKS (PAK_BYTES / BLOCKSIZE)

static u8 pak[PAK_BYTES] __attribute__((aligned(8)));
static int pakLoaded;
static volatile unsigned int dirtyLo = PAK_BYTES, dirtyHi; /* byte range not yet on the card */
static volatile unsigned int quietRetraces;

/* An empty pak: the layout libultra's osPfsInitPak and osPfsChecker expect
   from a formatted one bank (32 KB) pak. */
static void pak_format(void) {
    static const u16 idBlocks[] = { PFS_ID_0AREA, PFS_ID_1AREA, PFS_ID_2AREA, PFS_ID_3AREA };
    __OSPackId id;
    __OSInode inode;
    u16 sum, isum;
    int i;

    __builtin_memset(pak, 0, sizeof(pak));
    __builtin_memset(&id, 0, sizeof(id));
    id.repaired = 0xFFFFFFFF;
    id.random = 0x4E36345A;
    id.serial_mid = 0x4E363452554E5449ULL;
    id.serial_low = 0x4D45303030303031ULL;
    id.deviceid = PFS_ID_DEVICE_ID_BIT;
    id.banks = 1;
    id.version = 0;
    __osIdCheckSum(&id, &sum, &isum);
    id.checksum = sum;
    id.inverted_checksum = isum;
    for (i = 0; i < 4; i++) __builtin_memcpy(pak + idBlocks[i] * BLOCKSIZE, &id, sizeof(id));

    /* Inode table (page 1) and its copy (page 2): pages 0-4 hold the ID,
       inode and directory areas; 5-127 are free. Entry 0 holds the checksum
       of the entries from 5 on. */
    __builtin_memset(&inode, 0, sizeof(inode));
    for (i = 5; i < PFS_INODE_SIZE_PER_PAGE; i++) inode.inode_page[i].ipage = PFS_PAGE_NOT_USED;
    inode.inode_page[0].inode_t.page = (u8)__osSumcalc((u8 *)&inode.inode_page[5], (PFS_INODE_SIZE_PER_PAGE - 5) * 2);
    __builtin_memcpy(pak + 1 * PFS_ONE_PAGE * BLOCKSIZE, &inode, sizeof(inode));
    __builtin_memcpy(pak + 2 * PFS_ONE_PAGE * BLOCKSIZE, &inode, sizeof(inode));
    /* Directory (pages 3-4): all zero, no files. */
}

static void pak_load(void) {
    if (pakLoaded) return;
    pakLoaded = 1;
    if (plat_file_load(".mpk", pak, sizeof(pak)) != sizeof(pak)) {
        plat_log("n64rt: no Controller Pak image yet: starting a formatted one");
        pak_format();
        plat_file_store(".mpk", pak, sizeof(pak), 0, sizeof(pak));
    }
    plat_pak_dump(pak, 0, sizeof(pak));
}

/* The serial bus lock libultra's pak code takes: one bus, nothing to share. */
void __osSiGetAccess(void) {}
void __osSiRelAccess(void) {}

s32 __osPfsGetStatus(OSMesgQueue *queue, int channel) {
    (void)queue;
    if (!plat_pak_present(channel)) return PFS_ERR_NOPACK;
    pak_load();
    return 0;
}

s32 osPfsIsPlug(OSMesgQueue *mq, u8 *pattern) {
    int i;
    (void)mq;
    *pattern = 0;
    for (i = 0; i < MAXCONTROLLERS; i++)
        if (plat_pak_present(i) || plat_rumble_present(i)) *pattern |= 1 << i; /* any accessory */
    return 0;
}

s32 __osContRamRead(OSMesgQueue *mq, int channel, u16 address, u8 *buffer) {
    (void)mq;
    if (!plat_pak_present(channel)) return PFS_ERR_NOPACK;
    pak_load();
    if (address < PAK_BLOCKS) {
        __builtin_memcpy(buffer, pak + address * BLOCKSIZE, BLOCKSIZE);
    } else {
        /* Above 32 KB: the bank switch and the Rumble Pak's probe address.
           A plain one-bank pak reads zeros there. */
        __builtin_memset(buffer, 0, BLOCKSIZE);
    }
    return 0;
}

s32 __osContRamWrite(OSMesgQueue *mq, int channel, u16 address, u8 *buffer, int force) {
    unsigned int lock, at;
    (void)mq;
    (void)force;
    if (!plat_pak_present(channel)) return PFS_ERR_NOPACK;
    pak_load();
    if (address >= PAK_BLOCKS) return 0; /* bank switch: one bank only */
    at = address * BLOCKSIZE;
    /* libultra rewrites the ID and inode blocks unchanged at every start. */
    if (__builtin_memcmp(pak + at, buffer, BLOCKSIZE) == 0) return 0;
    lock = plat_lock();
    __builtin_memcpy(pak + at, buffer, BLOCKSIZE);
    if (at < dirtyLo) dirtyLo = at;
    if (at + BLOCKSIZE > dirtyHi) dirtyHi = at + BLOCKSIZE;
    quietRetraces = 0;
    plat_unlock(lock);
    return 0;
}

/* Called once per retrace: write what changed once the game has stopped
   writing for half a second. */
void n64rt_pak_flush(void) {
    static u8 copy[PAK_BYTES];
    unsigned int lock, lo, hi;
    if (dirtyLo >= dirtyHi || ++quietRetraces < 30) return;
    lock = plat_lock();
    lo = dirtyLo;
    hi = dirtyHi;
    __builtin_memcpy(copy, pak, sizeof(copy)); /* whole, in case the file must be rewritten */
    dirtyLo = PAK_BYTES;
    dirtyHi = 0;
    plat_unlock(lock);
    plat_file_store(".mpk", copy, sizeof(copy), lo, hi - lo);
    plat_pak_dump(copy, lo, hi);
}
