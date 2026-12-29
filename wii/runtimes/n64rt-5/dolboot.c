/* Starting another .dol in place of this program: see dolboot.h.

   The file is read into MEM2 (which neither the launcher nor a port loads
   into), then, with the devices shut down and interrupts off, its sections
   are copied to their addresses and the new program's entry point is called,
   the way the Homebrew Channel's own loader works. */
#include <fat.h>
#include <gccore.h>
#include <ogc/machine/processor.h>
#include <stdio.h>
#include <string.h>
#include <wiiuse/wpad.h>

#include "dolboot.h"

typedef struct {
    u32 textOff[7], dataOff[11];
    u32 textAddr[7], dataAddr[11];
    u32 textSize[7], dataSize[11];
    u32 bssAddr, bssSize, entry;
    u32 pad[7];
} DolHeader;

/* High MEM2, below the IPC buffers: nothing a port or the launcher allocates
   reaches it. */
#define MARK_ADDR ((volatile u32 *)0x933DFF00)
#define MARK_MAGIC 0x4E36344Cu /* "N64L" */

void dolboot_mark(void) {
    MARK_ADDR[0] = MARK_MAGIC;
    MARK_ADDR[1] = ~MARK_MAGIC;
    DCFlushRange((void *)MARK_ADDR, 32);
}

int dolboot_take_mark(void) {
    int marked;
    DCInvalidateRange((void *)MARK_ADDR, 32);
    marked = MARK_ADDR[0] == MARK_MAGIC && MARK_ADDR[1] == ~MARK_MAGIC;
    MARK_ADDR[0] = MARK_ADDR[1] = 0;
    DCFlushRange((void *)MARK_ADDR, 32);
    return marked;
}

static u32 cached(u32 a) { return (a & 0x1FFFFFFF) | 0x80000000; }

/* This program's own code and data: the new one must not load over them. */
extern char __app_start[], __bss_end[];

static int section_ok(u32 addr, u32 size) {
    u32 a = cached(addr), lo = cached((u32)__app_start), hi = cached((u32)__bss_end);
    if (size == 0) return 1;
    /* MEM1 above the exception vectors, clear of this program. */
    return a >= 0x80003400 && a + size <= 0x81800000 && a + size > a && (a + size <= lo || a >= hi);
}

int dolboot_run(const char *path, const char **why) {
    static const char *fail;
    FILE *f;
    long size;
    u8 *buf;
    DolHeader *h;
    u32 level __attribute__((unused));
    int i;

    if (why == NULL) why = &fail;
    f = fopen(path, "rb");
    if (f == NULL) {
        *why = "file not found";
        return -1;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < (long)sizeof(DolHeader) || size > 16 * 1024 * 1024) {
        fclose(f);
        *why = "not a program (.dol)";
        return -1;
    }
    {
        /* From the top of MEM2's free arena, below the marker. */
        u32 hi = (u32)SYS_GetArena2Hi(), lo = (u32)SYS_GetArena2Lo();
        if (hi > ((u32)MARK_ADDR & ~0xFFFu)) hi = (u32)MARK_ADDR & ~0xFFFu;
        buf = (u8 *)((hi - (u32)size) & ~31u);
        if ((u32)buf < lo || (u32)buf > hi) buf = NULL;
        else SYS_SetArena2Hi(buf);
    }
    if (buf == NULL) {
        fclose(f);
        *why = "not enough memory";
        return -1;
    }
    if (fread(buf, 1, size, f) != (size_t)size) {
        fclose(f);
        *why = "could not read the file";
        return -1;
    }
    fclose(f);

    h = (DolHeader *)buf;
    for (i = 0; i < 7; i++) {
        if (h->textSize[i] && (h->textOff[i] + h->textSize[i] > (u32)size || !section_ok(h->textAddr[i], h->textSize[i]))) {
            *why = "unexpected program layout";
            return -1;
        }
    }
    for (i = 0; i < 11; i++) {
        if (h->dataSize[i] && (h->dataOff[i] + h->dataSize[i] > (u32)size || !section_ok(h->dataAddr[i], h->dataSize[i]))) {
            *why = "unexpected program layout";
            return -1;
        }
    }
    if (!section_ok(h->bssAddr, h->bssSize) || !section_ok(h->entry, 4)) {
        *why = "unexpected program layout";
        return -1;
    }

    /* Leave cleanly: the new program sets everything up again. */
    fatUnmount("sd:");
    fatUnmount("usb:");
    WPAD_Shutdown();
    VIDEO_SetBlack(true);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
    _CPU_ISR_Disable(level); /* the new program installs its own exception handlers */

    /* Zero the bss first: the data sections may lie inside it (the ports put
       their N64-placed data in the middle of their memory). */
    if (h->bssSize) memset((void *)cached(h->bssAddr), 0, h->bssSize);
    for (i = 0; i < 7; i++) {
        if (h->textSize[i]) {
            void *dst = (void *)cached(h->textAddr[i]);
            memcpy(dst, buf + h->textOff[i], h->textSize[i]);
            DCFlushRange(dst, h->textSize[i]);
            ICInvalidateRange(dst, h->textSize[i]);
        }
    }
    for (i = 0; i < 11; i++) {
        if (h->dataSize[i]) {
            void *dst = (void *)cached(h->dataAddr[i]);
            memcpy(dst, buf + h->dataOff[i], h->dataSize[i]);
            DCFlushRange(dst, h->dataSize[i]);
        }
    }
    ((void (*)(void))cached(h->entry))();
    return -1; /* not reached */
}
