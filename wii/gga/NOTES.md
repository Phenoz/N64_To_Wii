# Goemon's Great Adventure: porting notes

Decomp: github.com/PandaPandel/Goemons-Great-Adventure-Decomp, commit
cd9fc66 (2026-10-26), CC0. Version: USA (`goemonsgreatadv.us`), SHA-1
9f9e860816f9e2a68bb5f4f56086e0c7450c64d7, 16 MiB. (Europe: Mystical Ninja 2
Starring Goemon.) The user's ROM is in the repo root; the decomp is cloned to
`gga-decomp/` (git-ignored).

Status (2026-12-01): matches the original in Dolphin from the KCEO logo
through the title, the Rumble Pak notice, Choose Player and the forest
intro with its dialogue to the castle (tests `boot`, `newgame`; also in
strict mode). On the SD card for a first run on the Wii
(`HARDWARE-TESTS.md`).

## Building the decomp (step 1)

`python -m venv .venv; .venv/bin/pip install -r requirements.txt;
.venv/bin/python canon-decompilation-tools/build_rom.py --setup`, then the
same without `--setup`. Setup fetches IDO 5.3 and 7.1 (ido-static-recomp
v1.2, pinned by sha256) and asm-processor. On Linux it wants
`tools/mips64/bin/mips64-elf-{as,ld,objcopy}` (the decomp has not been
tried on Linux before). The project's `toolchain/mips/usr/bin/mips-linux-gnu-*`
work, with `toolchain/env.sh` sourced for their libraries: `as` as a
symlink; `ld` and `objcopy` through small wrapper scripts, because Ubuntu's
binutils name the bare-metal targets differently (`-m elf32ebmip` becomes
`elf32btsmip`, `elf32-bigmips` becomes `elf32-tradbigmips`). With that,
both checksums print MATCH (2026-12-01, about 5 minutes). setup.sh should
create those three files.

## Intake (PORTING.md, step 0)

| Question | Answer |
|---|---|
| Complete? | Yes: "all 5,838 functions are C" (README); no INCLUDE_ASM. 23 kept fakematches |
| Graphics microcode | F3DEX2 (`gspF3DEX2_fifo`): the runtime's main one |
| OS layer | libultra (decompals/ultralib submodule), replaced by the runtime |
| Audio | libultra's `alSyn`/`alAudioFrame` (src/audio.c): the runtime's `audio_naudio.c` |
| Saves | Controller Pak (contpak.c) and the Rumble Pak: build libultra's pak code as for Snowboard Kids |
| Overlays | The hard part, below |

## TLB-mapped overlays and files

The ROM has 323 segments; 311 of them (`tlb_0016` ... in the yaml, C in
`src/tlb/tlb_NNNN_0.c` code and `_1.c` data, 377 files) are built at
VRAM 0x08000000 and run through the N64's TLB: `fileMapTlb` (file.c) maps
the loaded file's pages (4 KiB pages, 8 KiB apart, at most 31) at
0x08000000 with `osMapTLB`. Only one file is mapped at a time
(`gFileTlbFile`). Asset files have their own address ranges
(`gFileRamRangeTable`, 2,576 entries): 401 of them are at 0x08xxxxxx
(largest 0x1C3E0 bytes) and are TLB-mapped too (`fileIsTlbMapped`: they
are loaded page-aligned with `heapMallocPage`); the others (0x01/0x03/0x04/
0x05...) look like RSP segment addresses.

For the Wii:
- The overlays' code is C, so it can be linked at ordinary addresses, one
  copy each. The main code calls overlay functions by name (it includes
  `tlb/tlb_NNNN.h`, e.g. dmenu.c), so the linker resolves them; only 2
  non-static function names repeat across `src/tlb/*_0.c` (rename them
  under TARGET_WII).
- But the main code also reads mapped data by address: font.c reads text
  "in the file mapped at 0x08000000", face.c uses task variables at
  0x08000020-0x08000030.
- Data at 0x08xxxxxx read by the CPU (pointers inside loaded files) needs
  the address to work. The Broadway MMU can do what the TLB did: a DBAT
  maps 0x08000000 (128 KiB block covers the largest file) to the file's
  memory, if the file is placed 128 KiB-aligned (`heapMallocPage` under
  TARGET_WII, or a dedicated aligned buffer the file is loaded into). A
  page table would allow 4 KiB granularity, but libogc runs on BATs only.
- If a loaded file holds pointers to overlay functions (0x08xxxxxx code
  addresses), calls through them need a lookup from the N64 address to the
  Wii function, as for the other same-address images (BattleTanx notes).

## The Wii build (step 2)

- `Makefile`: every C file the original links (from its map), main and all
  377 TLB overlay files; libultra's gu maths, two audio pieces and its
  Controller Pak file system (on the runtime's contpak.c); zlib's inflate
  half. `-DAVOID_UB` (the decomp's own fixes for calls that relied on
  leftover registers), `-fsigned-char` (IDO's -signed). romdecode.c's
  calloc/free (for zlib) are renamed so they do not replace the C
  library's. The game runs in 4 MB (no Expansion Pak); variables at their
  N64 addresses in 0x80000400-0x801738A0 and 0x801BA8A0-0x80400000.
- Code overlays 6, 8, 9, 10 (file.c patch): their files are not copied
  (that would put MIPS code over the variables at 0x800C7B10, or over
  overlays 8-10's bss, which has no C definitions and stays at its N64
  addresses in the shared slot 0x801738A0). 8-10's slot is cleared on load,
  as the N64 load clears their bss: without it the title screen inherited
  the logo's leftover values.
- Overlay variables (`ovl_sections.py`, `gen_ovl_table.py`, gga_stubs.c):
  overlays 8-10 and every TLB overlay get their initial data back on each
  load of their file (392 KB kept at start), as on the N64.
- TLB variables (`tlb_vars.txt`, `tlb_vars.py`, gga_stubs.c): 67 variables
  exist only at 0x08xxxxxx (the scenario file's `scFileVar*`, and TLB
  overlays' bss declared without a C definition). Each use is rewritten to
  go through `gga_tlb()`, a software TLB filled by the game's own
  `osMapTLB` calls. Regenerate tlb_vars.txt from the link's
  `build/n64_syms.ld` (lines `= 0x08...`) if the decomp changes. A use
  that casts the address to an integer gets the N64 address itself:
  scenario.c finds the script variables with `fileRamAddrAt(file, (u32)
  scFileVarPlayer)`, keeping the low 24 bits as an offset; through the
  software TLB that was a RAM address, and the cutscene dialogue boxes
  were missing.
- Converting an overlay's address to RAM (`fadeSegToRam` in fade.c,
  `floadSegToRam` in fileload.c; patch): the overlay's data is built into
  the Wii program, so an address already in it is returned as it is. The
  title screen's picture display list went through there into the frame
  buffer's memory and the renderer looped. `gfxSegmentToRam` and stage.c's
  conversion already pass such addresses through.
- To find a bad display-list pointer: build with a force-included header
  that wraps `gSPDisplayList` to log `__FILE__`/`__LINE__` for targets
  outside game memory (how fadeSegToRam was found).
- Watch for: pointers tagged with 0x40000000 (`resPush(file, ram |
  0x40000000)` for TLB-mapped files) land in the Wii's uncached mirror of
  the same memory (0xC0xxxxxx): coherence with the cached view is a
  real-hardware question (HARDWARE-TESTS.md once it runs there).

## Task handlers in TLB-mapped files (2026-12-01)

Entering the first stage from the world map crashed (jump to 0x08000000
from tskSendMsg, tmanager.c): a task whose handler was set from the game's
data holds the N64 address of a function in its (TLB-mapped) file.
tskSendMsg maps the task's file before the call, so under TARGET_WII a
handler at 0x08xxxxxx is looked up with gga_func (decomp-wii.patch).

## The attract demo (2026-12-04)

Leaving the title alone starts the first demo (stage 2, two players, input
replayed from tlb_0184_0.c's demo1Keys). The port crashed in it: the
renderer read program code as a display list (0x8049E7D0, inside
bePsmokeGreyProc) and later a libogc timer jumped to 0.

Cause: gasya_hasi (tlb_0038.c) takes its display list through
`fadeSegToRam(gasyaHasiDlB, file)`. gasyaHasiDlA/B are second names the
decomp gives gasyaHasiDl (0x080047D0) for matching only (undefined_syms.txt);
on the Wii the list itself is built into the program, but the extra names
stay file addresses, so fadeSegToRam added the offset to the file's base
(an address in the program). The patch uses gasyaHasiDl under TARGET_WII.
The same search (undefined_syms.txt names at 0x08xxxxxx whose N64 address
another name, built into the program, shares) found two flags written under
a second name through the software TLB while the game reads the variable
in the program: `bfriAttackSoundedSet` (tlb_0325_1.c) and
`demo22HyotanSndOnceClr` (tlb_0031_1.c), both now written by their own
names. The other matches are different files sharing addresses.

Found by: `make GAME_DEBUG="-include <header>"` (now in this Makefile too)
with a header wrapping gSPDisplayList to log `__FILE__`/`__LINE__` for
targets above 0x80400000 (static lists built into the program also show;
compare with the program's .text range), then temporary logs in
frmCreate and eneNewAnime2 with `__builtin_return_address(0)`. The
renderer's "unhandled display list command" message now names the last
display list call.

The heap crash (fixed the same day): the transfer enemy (tlb_0102.c) makes
its ride from `fileRamAddrAt(0x66, (u32) transferRideData)`. That keeps
the low 24 bits of the address as an offset into file 0x66; on the Wii the
data is in the program (0x807B8F30), so the ride pointed 0x7B8F30 past the
file, into the Wii's heap, and wrote there: newlib's `free` then crashed,
the HUD's textures were garbled and the demo played out differently.
`fileRamAddrAt`, `geoSegToRam` and `vramCollToRam` now pass addresses in
the program through, as fadeSegToRam does. Found with `N64RT_HEAPCHECK`
(gfx_gx.c: walks newlib's heap) called after each task in tskSendMsg
(temporarily): the first bad chunk came right after "transfer"'s create.
Texture checksums found nothing, and 64 spare bytes per texture hid the
crash (the layout moved), which said the writes went to one fixed place.
`demo` now matches the original (typical diff 8, strict clean).

The faint lines across the demo stage's sky (fixed the same day): the
background is 16 x 128 strips of a CI4 picture drawn as texture rectangles
at one texel per pixel, bilinear. The GPU draws twice the lines, and its
first sub-row of each strip sampled a quarter texel above the strip's first
row, blending in the wrapped bottom row (dark ground). Texture rectangles
at one texel per pixel now use point sampling (gfx_f3dex2.c tex_rect),
which is the RDP's picture exactly. The reference (Glide64) shows a dark
fringe along the mountains' edge, by its own filtering; the port no longer
does.

## The freeze after some minutes (Wii, 2026-12-07; fixed)

On the Wii the game froze after a while; the log's hang report had the game
thread waiting on `gFrameDueMsgQ` and the retrace count still climbing. The
runtime's `osSetIntMask` did nothing, but the game's threads are platform
threads switched on interrupts, so two of them could edit the scheduler's
client list at once and lose a client, which then never got its retrace.
`osSetIntMask` now really turns interrupts off (and on again when the mask
asks for retraces). The suite's scores are unchanged.

## The ground under the Impact's opponents (2026-12-27)

`vramCheck` and `vramCheckGround` (bmove.c) put a boss's frame on the ground
with a ray from (x, y, z), three float parameters, and pass `(Vec3f *) &x`.
The N64 keeps the three side by side in the caller's frame; GCC stored only
x, and the ray started at x with two stale words for y and z. Two bosses'
code (tlb_0323_0.c, tlb_0326_0.c) also passed `vramCheck` their point as a struct
by value through a cast, an address on the PowerPC. Both fixed under
`TARGET_WII`. Found with GCC's warning for casts between function types, and
a search for addresses of scalar parameters used as something larger.

## The function check (2026-12-27; PORTING.md, step 3)

633 functions run in frames of the tests, none of them wrong (two differ
through the tool), and 2,246 with made-up arguments. The 26 that differ there:
functions with an address the tool does not know, order of random numbers
(`effectStarProc`: GCC works out arguments in another order) and values the
game never has. `near` in `dochukiBehimosProc` is never set in the original
either.
