/* Goemon's Great Adventure on the Wii: the pieces of the N64 boot and
   system code the port replaces. */
#include <ultra64.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"

/* Code overlays (ovl_table.c, generated): overlays 8-10 and the TLB
   overlays, by file number. The N64 copies an overlay in from the cartridge
   each time the game loads its file, so its variables start from their
   initial values and its bss is clear. Here every overlay is built in; the
   initial data is kept at start and put back on each load. */
struct GgaOverlay {
    unsigned int file;
    char *data, *dataEnd, *bss, *bssEnd;
};
extern const struct GgaOverlay gGgaOverlays[];
static char *sOverlayInitial; /* every overlay's data, one after another */

static void gga_overlays_init(void) {
    const struct GgaOverlay *o;
    u32 total = 0;
    char *p;
    for (o = gGgaOverlays; o->file != 0; o++)
        if (o->data) total += o->dataEnd - o->data;
    p = sOverlayInitial = malloc(total ? total : 1);
    for (o = gGgaOverlays; o->file != 0; o++) {
        if (!o->data) continue;
        memcpy(p, o->data, o->dataEnd - o->data);
        p += o->dataEnd - o->data;
    }
    plat_log("gga: %u bytes of overlay data kept", (unsigned)total);
}

/* Which of overlays 8-10 is in the shared slot (gga_func). */
static u32 sSlotOverlay;

/* file.c (patch): the game loaded a file; if it is a code overlay, reset
   its variables. */
void gga_overlay_loaded(u32 file) {
    const struct GgaOverlay *o;
    char *p = sOverlayInitial;
    if (file >= 8 && file <= 10) sSlotOverlay = file;
    for (o = gGgaOverlays; o->file != 0; o++) {
        u32 n = o->data ? o->dataEnd - o->data : 0;
        if (o->file == file) {
            if (n) memcpy(o->data, p, n);
            if (o->bss) memset(o->bss, 0, o->bssEnd - o->bss);
            return;
        }
        p += n;
    }
}

extern void gga_main(void);
void gga_entry(void) {
    gga_overlays_init();
    gga_main();
}

/* RSP microcode: the runtime interprets display lists and audio itself, so
   only the addresses the game puts in its task structures are needed. */
long long int rspbootTextStart[1], rspbootTextEnd[1];
long long int gspF3DEX2_fifoTextStart[1], gspF3DEX2_fifoTextEnd[1], gspF3DEX2_fifoDataStart[1], gspF3DEX2_fifoDataEnd[1];
long long int aspMainTextStart[1], aspMainTextEnd[1], aspMainDataStart[1], aspMainDataEnd[1];

/* The reverb's parameters: the runtime's synthesizer has its own effect,
   set up once (audio_naudio.c). */
ALFxRef alSynGetFXRef(ALSynth *s, s16 bus, s16 index) {
    (void)s; (void)bus; (void)index;
    return NULL;
}
extern void n64rt_audio_fx_param(int id, s32 v);
void alSynSetFXParam(ALSynth *s, ALFxRef fx, s16 paramID, void *param) {
    (void)s; (void)fx;
    n64rt_audio_fx_param(paramID, *(s32 *)param);
}

/* The SRAM handle (dma.c): the game does not save to SRAM; the handle is
   only set up. */
s32 osEPiLinkHandle(OSPiHandle *h) {
    (void)h;
    return 0;
}

/* The TLB, in software. file.c maps a loaded file at 0x08000000 (its own
   address range for TLB-mapped asset files) in entries of two 4 KiB pages,
   even and odd. The TLB overlays' code is built into the Wii program, but
   the variables that exist only at those addresses (tlb_vars.txt: the
   scenario file's variables, the overlays' bss) are reached through
   gga_tlb(), which tlb_vars.py puts in place of each use. */
#define TLB_ENTRIES 32
static struct {
    u32 vaddr, even, odd; /* 0 vaddr: unused */
} sTlb[TLB_ENTRIES];

void osMapTLB(s32 index, OSPageMask pm, void *vaddr, u32 evenpaddr, u32 oddpaddr, s32 asid) {
    (void)pm; (void)asid;
    if (index < 0 || index >= TLB_ENTRIES) return;
    sTlb[index].vaddr = (u32)vaddr;
    sTlb[index].even = evenpaddr;
    sTlb[index].odd = oddpaddr;
}

void osUnmapTLBAll(void) {
    memset(sTlb, 0, sizeof(sTlb));
}

/* Where a TLB address is now. Unmapped: a scratch page, reported once per
   address (on the N64 that access would have been a TLB miss). */
void *gga_tlb(unsigned int addr) {
    static u8 scratch[0x2000] __attribute__((aligned(8)));
    int i;
    for (i = 0; i < TLB_ENTRIES; i++) {
        u32 off = addr - sTlb[i].vaddr;
        if (sTlb[i].vaddr != 0 && off < 0x2000) {
            u32 phys = (off < 0x1000 ? sTlb[i].even : sTlb[i].odd) + (off & 0xFFF);
            return (void *)(0x80000000u | (phys & 0x1FFFFFFF));
        }
    }
    {
        static u32 reported[16];
        int k;
        for (k = 0; k < 16 && reported[k] != 0 && reported[k] != addr; k++) {}
        if (k < 16 && reported[k] == 0) {
            reported[k] = addr;
            plat_log("gga: TLB address %08x read while unmapped", addr);
        }
    }
    return scratch;
}

s32 osAfterPreNMI(void) { return 0; }
void osSyncPrintf(const char *fmt, ...) { (void)fmt; }
void rmonPrintf(const char *fmt, ...) { (void)fmt; }

/* gu/libm_vals.s: the quiet NaN cosf and sinf return. (gu/sqrtf.s is the
   C library's sqrtf here.) */
const union { u32 i; float f; } gga_qnan __asm__("__libm_qnan_f") = { 0x7F810000 };


/* A game function by its N64 address (func_table.c, generated), for calls
   through an address read from data (scenario.c's command 11). TLB overlay
   functions (0x08xxxxxx) are those of the file mapped now; 0x801738A0 up,
   those of the overlay loaded in the shared slot. */
struct GgaFunc {
    unsigned short file;
    unsigned int addr;
    void (*fn)(void);
};
extern const struct GgaFunc gGgaFuncs[];
extern const int gGgaFuncCount;
extern u32 gFileTlbFile;

void *gga_func(u32 addr) {
    u32 file = 0;
    int lo = 0, hi = gGgaFuncCount - 1;
    if ((addr >> 24) == 0x08) file = gFileTlbFile;
    else if (addr >= 0x801738A0u && addr < 0x801BA8A0u) file = sSlotOverlay;
    while (lo <= hi) { /* sorted by (file, addr) */
        int mid = (lo + hi) / 2;
        const struct GgaFunc *f = &gGgaFuncs[mid];
        if (f->file == file && f->addr == addr) return (void *)f->fn;
        if (f->file < file || (f->file == file && f->addr < addr)) lo = mid + 1;
        else hi = mid - 1;
    }
    {
        static u32 reported[8];
        int k;
        for (k = 0; k < 8 && reported[k] != 0 && reported[k] != addr; k++) {}
        if (k < 8 && reported[k] == 0) {
            reported[k] = addr;
            plat_log("gga: no Wii function for N64 address %08x (file %u)", addr, file);
        }
    }
    return NULL;
}
