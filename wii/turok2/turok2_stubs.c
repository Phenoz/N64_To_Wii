/* Turok 2 on the n64rt runtime: the start-up the N64's boot code did, and the
   N64 code addresses the game's data holds (NOTES.md).

   The game's code ran at 0x00200500 (engine) and 0x00400000 (the VM module)
   through the TLB. Its data (handler tables, menu items, the VM module's
   descriptors) holds those addresses, thousands of them. The Wii maps the
   two ranges with block address translation onto 3 MB of MEM2, and every
   N64 function address there gets a branch to the Wii function (through a
   pool of long jumps: the Wii program is too far for a direct branch). */
#include <ultra64.h>
#include <string.h>
#include "plat.h"

/* Settings menu: three and four players at 30 frames a second instead of 20
   (CEngineApp__Update). */
const int n64rt_game_options = N64RT_OPT_SMOOTH_SPLIT;

/* libogc's (its headers' types clash with ultra64.h's). */
void *SYS_GetArena2Hi(void);
void *SYS_GetArena2Lo(void);
void SYS_SetArena2Hi(void *);

extern const struct { unsigned int n64; void *wii; } turok2_code_table[];

#define ENGINE_LO 0x00200000u /* 2 MB: the engine's code, then the jump pool */
#define ENGINE_SIZE 0x200000u
#define POOL 0x002C4000u
#define VM_LO 0x00400000u /* 4 MB: the VM module, then the regions VM_Alloc adds */
#define VM_SIZE 0x400000u
#define VM2_LO 0x00800000u /* 1 MB: the rest of the sound data */
#define VM2_SIZE 0x100000u
#define VM_END (VM2_LO + VM2_SIZE)

/* What the boot copied from ROM 0x1000 (1 MB to 0x80000400), from where the
   data starts: below it is code, which runs from the mapped range here, and
   the Wii's own exception vectors. */
#define DATA_LO 0x800A51F8u
#define IMAGE_HI 0x80100400u
#define ROM_IMAGE 0x1000u
/* The VM module as VM_Initialize maps it: 0x80 pages of ROM 0x14A000 at
   0x00400000. VM_Alloc's regions follow from page 0x480. */
#define ROM_VM 0x14A000u
#define VM_BYTES 0x80000u

static u32 engine_phys, vm_phys, vm2_phys;

/* Block address translation. Broadway has eight IBAT/DBAT pairs (4-7 when
   HID4[SBE] is set); a pair whose upper half is not valid is free. */
#define SPR_GET(n) ({ u32 _v; __asm__ volatile("mfspr %0," #n : "=r"(_v)); _v; })
#define SPR_SET(n, v) __asm__ volatile("mtspr " #n ",%0\n\tisync" : : "r"(v))

static u32 bat_get(int i, int data, int upper) {
    switch ((i << 2) | (data << 1) | upper) {
    case 0: return SPR_GET(529); case 1: return SPR_GET(528); case 2: return SPR_GET(537); case 3: return SPR_GET(536);
    case 4: return SPR_GET(531); case 5: return SPR_GET(530); case 6: return SPR_GET(539); case 7: return SPR_GET(538);
    case 8: return SPR_GET(533); case 9: return SPR_GET(532); case 10: return SPR_GET(541); case 11: return SPR_GET(540);
    case 12: return SPR_GET(535); case 13: return SPR_GET(534); case 14: return SPR_GET(543); case 15: return SPR_GET(542);
    case 16: return SPR_GET(561); case 17: return SPR_GET(560); case 18: return SPR_GET(569); case 19: return SPR_GET(568);
    case 20: return SPR_GET(563); case 21: return SPR_GET(562); case 22: return SPR_GET(571); case 23: return SPR_GET(570);
    case 24: return SPR_GET(565); case 25: return SPR_GET(564); case 26: return SPR_GET(573); case 27: return SPR_GET(572);
    case 28: return SPR_GET(567); case 29: return SPR_GET(566); case 30: return SPR_GET(575); default: return SPR_GET(574);
    }
}

static void bat_set(int i, int data, int upper, u32 v) {
    switch ((i << 2) | (data << 1) | upper) {
    case 0: SPR_SET(529, v); break; case 1: SPR_SET(528, v); break; case 2: SPR_SET(537, v); break; case 3: SPR_SET(536, v); break;
    case 4: SPR_SET(531, v); break; case 5: SPR_SET(530, v); break; case 6: SPR_SET(539, v); break; case 7: SPR_SET(538, v); break;
    case 8: SPR_SET(533, v); break; case 9: SPR_SET(532, v); break; case 10: SPR_SET(541, v); break; case 11: SPR_SET(540, v); break;
    case 12: SPR_SET(535, v); break; case 13: SPR_SET(534, v); break; case 14: SPR_SET(543, v); break; case 15: SPR_SET(542, v); break;
    case 16: SPR_SET(561, v); break; case 17: SPR_SET(560, v); break; case 18: SPR_SET(569, v); break; case 19: SPR_SET(568, v); break;
    case 20: SPR_SET(563, v); break; case 21: SPR_SET(562, v); break; case 22: SPR_SET(571, v); break; case 23: SPR_SET(570, v); break;
    case 24: SPR_SET(565, v); break; case 25: SPR_SET(564, v); break; case 26: SPR_SET(573, v); break; case 27: SPR_SET(572, v); break;
    case 28: SPR_SET(567, v); break; case 29: SPR_SET(566, v); break; case 30: SPR_SET(575, v); break; default: SPR_SET(574, v); break;
    }
}

/* Maps [ea, ea + size) onto physical memory at phys, for code and data. */
static void map_block(u32 ea, u32 phys, u32 size) {
    int n = (SPR_GET(1011) & 0x02000000u) ? 8 : 4, i;
    u32 upper = (ea & 0xFFFE0000u) | (((size >> 17) - 1) << 2) | 2u; /* supervisor only */
    u32 lower = (phys & 0xFFFE0000u) | 2u;                           /* cached, read/write */
    for (i = 0; i < n; i++)
        if ((bat_get(i, 0, 1) & 3) == 0 && (bat_get(i, 1, 1) & 3) == 0) break;
    if (i == n) plat_fatal("turok2: no free BAT pair to map 0x%08x", (unsigned)ea);
    bat_set(i, 0, 0, lower);
    bat_set(i, 0, 1, upper);
    bat_set(i, 1, 0, lower);
    bat_set(i, 1, 1, upper);
    plat_log("turok2: BAT %d maps 0x%08x-0x%08x to physical 0x%08x", i, (unsigned)ea, (unsigned)(ea + size - 1),
             (unsigned)phys);
}

static void dc_flush(u32 lo, u32 size) {
    u32 a;
    for (a = lo & ~31u; a < lo + size; a += 32) __asm__ volatile("dcbf 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

static void ic_invalidate(u32 lo, u32 size) {
    u32 a;
    for (a = lo & ~31u; a < lo + size; a += 32) __asm__ volatile("icbi 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync\n\tisync" : : : "memory");
}

/* The two ranges, written through MEM2's cached mapping. */
static u8 *window(u32 ea) {
    if (ea >= VM2_LO) return (u8 *)(0x80000000u | (vm2_phys + (ea - VM2_LO)));
    if (ea >= VM_LO) return (u8 *)(0x80000000u | (vm_phys + (ea - VM_LO)));
    return (u8 *)(0x80000000u | (engine_phys + (ea - ENGINE_LO)));
}

static void map_code(void) {
    u32 hi = (u32)SYS_GetArena2Hi(), lo = (u32)SYS_GetArena2Lo(), base, n, pool = POOL;
    /* 8 MB, 4 MB aligned (a BAT block's physical address is aligned to its
       size): the 4 MB VM block, the engine's 2 MB, the last 1 MB of VM. */
    base = (hi - 0x800000u) & ~(VM_SIZE - 1);
    if (base < lo) plat_fatal("turok2: no room in MEM2 for the code ranges");
    SYS_SetArena2Hi((void *)base);
    vm_phys = base & 0x1FFFFFFFu;
    engine_phys = vm_phys + VM_SIZE;
    vm2_phys = engine_phys + ENGINE_SIZE;
    memset(window(ENGINE_LO), 0, ENGINE_SIZE); /* 0 is no PowerPC instruction: a stray jump stops there */
    memset(window(VM_LO), 0, VM_SIZE);
    memset(window(VM2_LO), 0, VM2_SIZE);
    memcpy(window(VM_LO), plat_rom + ROM_VM, VM_BYTES);
    for (n = 0; turok2_code_table[n].n64 != 0; n++) {
        u32 at = turok2_code_table[n].n64, to = (u32)turok2_code_table[n].wii;
        u32 *stub = (u32 *)window(pool);
        if (pool + 16 > ENGINE_LO + ENGINE_SIZE) plat_fatal("turok2: the jump pool is full");
        stub[0] = 0x3D800000u | (to >> 16);    /* lis r12,hi */
        stub[1] = 0x618C0000u | (to & 0xFFFF); /* ori r12,r12,lo */
        stub[2] = 0x7D8903A6u;                 /* mtctr r12 */
        stub[3] = 0x4E800420u;                 /* bctr */
        *(u32 *)window(at) = 0x48000000u | ((pool - at) & 0x03FFFFFCu);
        pool += 16;
    }
    dc_flush((u32)window(ENGINE_LO), ENGINE_SIZE);
    dc_flush((u32)window(VM_LO), VM_SIZE);
    dc_flush((u32)window(VM2_LO), VM2_SIZE);
    map_block(ENGINE_LO, engine_phys, ENGINE_SIZE);
    map_block(VM_LO, vm_phys, VM_SIZE);
    map_block(VM2_LO, vm2_phys, VM2_SIZE);
    ic_invalidate(ENGINE_LO, ENGINE_SIZE);
    ic_invalidate(VM_LO, VM_SIZE);
    plat_log("turok2: %u N64 function addresses branch to the Wii build", (unsigned)n);
}

/* The N64 main (Boot.c): marker check, BSS clear, osInitialize, Engine_Boot. */
extern s32 func_0028D380(void);

void turok2_entry(void *arg) {
    (void)arg;
    if (plat_rom_size < ROM_VM + VM_BYTES) plat_fatal("turok2: the ROM is too small");
    memcpy((void *)DATA_LO, plat_rom + ROM_IMAGE + (DATA_LO - 0x80000400u), IMAGE_HI - DATA_LO);
    map_code();
    func_0028D380(); /* returns: the runtime parks this thread */
}

/* The MIPS FPU's control register: the Wii's FPU keeps its own. */
u32 __osSetFpcCsr(u32 value) { (void)value; return 0x01000800u; }
u32 __osGetFpcCsr(void) { return 0x01000800u; }

/* libultra functions the decomp has no name for (versions/ultralib.us.txt). */
float sqrtf(float);
float cosf(float);
float sinf(float);
f32 func_00298470(f32 x) { return sqrtf(x); } /* sqrtf */
f32 func_002974C0(f32 x) { return cosf(x); }  /* gu cosf */
f32 func_002982F0(f32 x) { return sinf(x); }  /* gu sinf */
void *func_0029E460(void *dst, const void *src, s32 size) { return memcpy(dst, src, size); } /* memcpy */
/* osMapTLB and osUnmapTLB (stvm_tlb): the code ranges are mapped once at
   start (map_code). */
void func_0028EE40(s32 index, s32 pm, void *vaddr, u32 even, u32 odd, s32 asid) {
    (void)index; (void)pm; (void)vaddr; (void)even; (void)odd; (void)asid;
}
void func_0028EEC0(s32 index) { (void)index; }

/* The game's lock around state its threads share (55 files): interrupts off
   on the N64, the runtime's lock here. */
u32 __osDisableInt(void) { return plat_lock(); }
void __osRestoreInt(u32 state) { plat_unlock(state); }
OSThread *__osGetCurrFaultedThread(void) { return NULL; }

/* The RDP's next command buffer: the runtime draws the display lists itself. */
s32 osDpSetNextBuffer(void *buf, u64 size) { (void)buf; (void)size; return 0; }

/* A controller reset: the controllers need none here. */
s32 osContReset(OSMesgQueue *mq, OSContStatus *status) {
    (void)mq;
    (void)status;
    return 0;
}

/* The game's RNC ProPack unpackers (assembly in the decomp): the decomp's C
   one. Method 1 is given the packed data after the 18-byte header, method 2
   the header. */
#include "rnc.h"
static void rnc_unpack(const u8 *hdr, u8 *dst, u32 unpacked) {
    int64_t r = Rnc_Unpack(hdr, 0x7FFFFFFF, dst, unpacked, 0);
    if (r < 0) plat_log("turok2: RNC block at %p: %s", (const void *)hdr, Rnc_ErrorString(r));
}
s32 RNC_UnpackMethod1(const u8 *data, u8 *dst, u32 packed, u32 unpacked) {
    (void)packed;
    rnc_unpack(data - 18, dst, unpacked);
    return 0;
}
s32 RNC_UnpackMethod2(const u8 *hdr, u8 *dst, u32 packed, u32 unpacked) {
    (void)packed;
    rnc_unpack(hdr, dst, unpacked);
    return 0;
}

/* libultra's quiet NaN (its maths data), returned by the gu sinf/cosf. */
union { u32 bits; float f; } const turok2_qnan __asm__("__libm_qnan_f") = { 0x7F810000u };

/* VM_Initialize clears the TLB first. */
void __osUnmapTLBAll(void) {}

/* VM_Alloc and VM_Free (decomp-wii.patch, VM.c): the ROM range copied to
   the virtual address the pager would have given it (VM_AllocRegion: after
   the last region, page count rounded up to even). The sound bank's
   pointers are relocated to that address in the ROM (0x480000). */
static u32 vm_next_page = 0x480;
s32 turok2_vm_alloc(s32 size, s32 rom) {
    u32 pages = ((u32)size + 0xFFF) >> 12, ea = vm_next_page << 12;
    if ((u32)rom + (u32)size > plat_rom_size) plat_fatal("turok2: VM_Alloc past the ROM (0x%x, 0x%x)", (unsigned)rom, (unsigned)size);
    if (ea + (u32)size > VM_END) plat_fatal("turok2: VM_Alloc past the mapped range (0x%x bytes)", (unsigned)size);
    if (ea < VM2_LO && ea + (u32)size > VM2_LO) { /* the two VM blocks are apart in MEM2 */
        memcpy(window(ea), plat_rom + rom, VM2_LO - ea);
        memcpy(window(VM2_LO), plat_rom + rom + (VM2_LO - ea), ea + size - VM2_LO);
    } else {
        memcpy(window(ea), plat_rom + rom, size);
    }
    vm_next_page += pages;
    vm_next_page += vm_next_page & 1;
    plat_log("turok2: VM_Alloc ROM 0x%x, 0x%x bytes at 0x%08x", (unsigned)rom, (unsigned)size, (unsigned)ea);
    return (s32)ea;
}
void turok2_vm_free(s32 addr) { (void)addr; } /* only the two audio blocks, kept for the whole run */
