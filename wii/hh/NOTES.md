# Hybrid Heaven: porting notes

Decomp: github.com/southcitycapture/hybridheaven-decomp, commit 5538c99
(2026-12-12), CC0. 100% C (15,938 functions), byte-matching. Version: USA,
SHA-1 16dbc21620b52deab5c5abf8a309ac60adfbee85. Never on the Wii's Virtual
Console. The decomp is cloned to `hh-decomp/` (git-ignored) and built once
(`setup.sh`: its `tools/setup.sh`, then `. ./env.sh`, `make setup`,
`make`): the Wii build takes every name's address from its ELF,
`build/hybridheaven.elf`. Its repository lacks `src/asm_sdk/rspboot.s`,
which its libultra list names; the patch adds a stand-in that includes the
two functions splat disassembled from the player's ROM (`make setup`).

## Status (2026-12-21)

Boots in Dolphin through the logos and the title into the demo, and
matches the original (`boot`: 24/24, log clean; diff 4-10 except a fade at
frame 400 a few frames ahead, 23). The demo (`demo`: 26/26, log clean)
matches the original drawn by angrylion-rdp-plus (`REF_GFX=angrylion`,
2026-12-20: diff 6.6 / 30.1), with the colour combiner's NOISE as the RDP
draws it: the full-screen static before the demo and the faint tinted
grain over its pictures. Glide64mk2, the usual reference plugin, draws
neither. The demo runs by real time (`demoUpdateTimeline`), so its cuts
come some game frames later in the port, which keeps 30 frames a second
where the original fits fewer frames into the same time (tests/README.md).

2026-12-21: a new game and a fight. `newgame` (15/15, 5.5/20.0) creates
the game note on the Controller Pak, skips the opening cutscene into play
and opens the pause menu; `battle` (28/28, 3.4/6.5) plays Battle Mode's
first Creature Battle match: walking up, the fight, the move menu. Both
logs clean. Four bugs found on the way:
- Game Start said no Controller Pak was connected: only part of libultra's
  pak file system was built, and the runtime's weak stand-ins answered the
  rest (`osPfsFindFile`...) with "no pak". The Makefile builds all of 2.0J's
  `pfs*` units now (`ULTRA_J`).
- The intro skip froze on the cutscene's last picture, and in Battle Mode
  the hero turned in place and no fight began: `fileStreamEnd` cleared the
  file stream's busy flag as `D_8008D54C[4]`, which is `gMainWork.unk42A0`,
  around an inlined `fileStreamBegin` that sets it. GCC took them for two
  variables, dropped the second clear and kept begin's 1, so every stream
  stayed busy and `roomRequestChange` refused every room change after it.
  The patch makes `D_8008D54C` an offset of `gMainWork`. static_checks.py
  has a new check for this (two-names).
- The battle menu had no move names: file 57's punch count `D_8038CD70`,
  followed by the list the menu reads at +4, shares its name with file 99's
  string at the same address, and the port had linked the name to the
  string's Wii copy. gen_syms.py places read-only data at its N64 address
  whenever another object uses the name.
- Step never failed: `battleCalcHitDamage` calls `battleSetHitReaction`
  with one argument where it reads two; an earlier review had marked it
  harmless. The original passed `self` (argfix.txt).

Sound (`AUDIO=1`, `battle`): the same music and effects at the original's
pitch and level. Strict mode passes both tests the same. Not tested yet:
a save to the pak from the game itself, and loading it.

Fixed on the way (each in PORTING.md's failure signatures):
- The boot loaded overlay file008 to `D_80107830`, which gen_syms.py had
  made the Wii copy of the overlay's first function: a `D_` name at a
  function's address is now the address.
- `hh_sqrtf` compiled into a branch to itself (GCC turns `(float)sqrt(x)`
  into `sqrtf`): a `volatile double` in between. `D_8002FC20` (sqrtf,
  called by address) had no branch: the WII_NAMES stand-ins get main's.
- The 3D microcode is F3DEX2 (the ROM's "F3DEX fifo 2.06"); a `--defsym`
  that named it F3DEX 1.x made every stage list run to the 4 million
  command cap (a tenth of the speed). Removed.
- `-z muldefs` hid 13 overlay functions from the N64 symbol table (a name
  another overlay also defines): no branch, and the Wii link dropped them.
  gen_syms.py takes a `func_XXXXXXXX`'s address from its name (file 25's
  `func_801BF1A0`, the demo's set-up).
- Read-only data at an address where another overlay has a function is
  placed at its N64 address: the demo calls `D_8038BD3C()` (file 100's
  `demoCamReady`), and file 57's string of that name had taken the call.
- An overlay read away from its link address (file 24 at the heap top,
  `fileLoadAlloc`) is data: the hook writes no branches into it and leaves
  the running copy's statics alone.
- `cam_free_main`'s `mode = mode++` (unsequenced): the original's order.

The reference runs without the Expansion Pak, as the port (game.conf):
with it, the original shows an "Expansion Pak Enhanced" screen first.

## Intake (PORTING.md, step 1)

- Compiler IDO 5.3/7.1, libultra 2.0J (ultralib, built from its source in
  the decomp; here the runtime's, with a few units from ultralib).
- Graphics: F3DEX 1.x (`gGspF3dexFifoText`, 0x800351A0; the link names it
  `gspF3DEX_fifoTextStart` so the runtime picks it).
- Sound: libultra's classic synthesizer (`alSynNew`, `alAudioFrame`): the
  runtime's mixer (classic mode).
- Saves and rumble: the Controller Pak, the Rumble Pak.
- Layout: `main` uncompressed at ROM 0x1060, linked at 0x80000460, its BSS
  0x8004DBD0-0x800CE990. Then the files: a ROM table (`D_80038FE0`, 625
  files, some Konami-LZ compressed) and each file's RAM range
  (`gFileRamRangeTable`). 91 code overlays in 13 slots; file 8 has its slot
  to itself, the others share (28 cutscene overlays at 0x801E1BE0, 41 at
  0x8038CFC0, ...). Files 3 and 6 are the high-resolution frame buffers at
  0x80400000 up (Expansion Pak only): `osGetMemSize` says 4 MB.
- The game loads its overlays itself (`fileLoad`, `fileLoadStep`).

## How it is built

As Hot Wheels (wii/hwtr), with overlays. At start `hh_entry` copies main
(from 0x80003400: below it the Wii keeps its exception vectors) to its N64
address and clears the RAM above it to 4 MB. `gen_syms.py` reads the
decomp's ELF and section table:

- main's functions get branches at their N64 addresses to their Wii
  functions; the 66 below 0x80003400 have no room for one, and pointers to
  them in loaded data are rewritten instead;
- each code overlay has a table of its own; the game's loaders call
  `hh_overlay_loaded` (decomp patch) after each file, which writes that
  overlay's branches, so a call by address reaches the overlay loaded
  there, as on the N64;
- a name other code calls in a shared slot is its N64 address (that
  branch); in main or file 8, its Wii function;
- the data and BSS an overlay in a shared slot defines are at their N64
  addresses (a linker script assignment), where each load of the overlay
  puts its first values, as on the N64. Its read-only data stays in the
  Wii program, and so do its statics (14, e.g. a cutscene's `phase`),
  which the hook sets to their first values at each load
  (`hh_ovl_objs.py`).

The decomp links with `-z muldefs`: overlays sharing a slot define the
same names (`func_802408F0` in files 12-22). `hh_ovl_objs.py` gives each
overlay's copy a name of its own (`<name>__hh_fileNNN`). Main's and file
8's variables are placed at their N64 addresses by `gen_layout.py`.

Each source goes through `hh_fix.py` before the shared rewrites:
hexadecimal numbers like `0xEFE-0xEF2` (one token to GCC), calls with
another argument count than the prototype in force (through an
unprototyped cast), the decomp's per-function renames
(`#define f f__caller`), block-scope `extern` function declarations used
elsewhere in the file, K&R definitions whose prototype has narrower
parameters, and arrays of a struct not complete where they are declared.

Built from the decomp: the game, minus its own copies of libultra's PI
manager and synthesizer (the runtime's). From ultralib: gu's cosf, sinf,
lookat, lookathil, ortho, perspective; the pak file system (contpfs, crc,
pfsselectbank, pfschecker, pfsrepairid, as 2.0J); the sound bank set-up
(bnkf). `hh_stubs.c`: the entry, the overlay hook, the libultra functions
the game calls by address whose source is not built (sqrtf, bzero, the
64-bit helpers, ...), the reverb's parameters.

## Changes to the decomp (decomp-wii.patch, under TARGET_WII)

- `src/main/80004310.c`: `fileLoad` and `fileLoadStep` call
  `hh_overlay_loaded` after each file.
- `src/main/80000460.c`: `mainFaultPrintData_Struct`'s `pad2` has a
  negative size, which IDO wrapped to put `unk120` at 0x120 (inside
  `sub`); the same layout as two overlapping structs.
- `src/file008/801393D0.c`: a struct passed by value under another
  struct's name.
- `src/main/8001A490.c`: `winSet`, `msgPrintf` and `dbgPrintf` read their
  extra arguments from the stack after the named ones (MIPS callers put
  them there); the PowerPC passes them in registers: `<stdarg.h>`'s
  `va_arg` (static_checks stack-varargs).
- `src/file008/80117610.c`: four products of `(sp9C = cos(pitch), cos(yaw))`
  and a term that reads `sp9C`. IDO evaluated left to right; GCC may read
  `sp9C` first: set before (arg-order).
- `src/file010/801FF180.c`: `itemObjMain` calls an item's handler with no
  arguments; the original's a0 and a1 were still its own (dropped-arg).
- `src/file008/8010E680.c`: the debug camera's `mode = (mode < 3) ? mode++ : 1`
  is unsequenced; the original stores the mode, then the mode + 1 (GCC
  dropped the increment).
- `src/file008/80124ED0.c`, `src/main/800036D0.c`, `src/file016/802473E0.c`,
  `src/file024/801CA640.c`: one address under two names (the file
  stream's flags, the ROM decoder's state, a motion flag, the costume
  code's byte) given one name, as GCC takes different variables never to
  overlap (static_checks two-names; Status).
- `src/asm_sdk/rspboot.s`: the stand-in above (not under TARGET_WII: the
  N64 build needs it).

## Static checks (static_checks.py, 2026-12-19)

618 findings. Done: stack-varargs (3), arg-order (the 4 that matter; the
other `(t = x, t == 0) || ...` are sequenced), dropped-arg (1).
overlay-call (312): handled by the design (a name in a shared slot is its
N64 address).

- param-type (72 → 1): float/integer mismatches are wrapped by
  gen_float_wrappers.py `--renames` (103 wrappers, also under the renamed
  names `f__caller`); the one left passes -1 to an s16, harmless.
- no-return (51): harmless. No caller reads these; the two used through
  tables are mid-routines, which are `void` (`GObjProc`).
- arg-count (166): calls that pass fewer arguments than the function takes,
  where the original's registers still held the rest. All gone through with
  wii/tools/argregs.py and fixed in `argfix.txt`, which hh_fix.py applies
  before compiling. Most pass the caller's own parameter on; some callers
  were themselves decompiled with too few parameters (mid-routines, called
  with the object and its parts) and get theirs added. Two were real
  mistakes: `battleHitHeightLevel` took a Vec3f by value (MIPS passes it in
  registers, PowerPC by pointer). `itemAddCount` at 80376160.c:615 passes 0
  for a value the original left over from msgPrintf (a guess, see the
  file). The ones whose missing argument is never read are listed there as
  checked. static_checks.py counts 8001A490.c without the patch's lines, so
  its line numbers there are off.
- two-names (2026-12-21, 33 at first): four fixed in the patch (writes
  under one name, then a read or another write under the other, with no
  call between); the rest are safe shapes, listed in checks-reviewed.txt.
  All reviewed arg-count calls were checked again against their callees:
  `battleSetHitReaction` was the only wrong one.
- To review: short-array (6; the build has
  `-fno-aggressive-loop-optimizations`, which covers loops), placement (3,
  `__osPfsInodeCache*`).

## Next

1. A save from the game and loading it (`pak from newgame`-style: a test
   that saves, then one that starts from its pak). The game saves only at
   save points (file 56's `savePoint*`, an item box of style 2); a walk
   from the corridor (2026-12-22) reached the room with the ladder, and
   where the first save point is is not known yet. 2026-12-22: walking
   straight ahead (stick up) from the corridor ends at a ladder (the
   hero at x -300, z -466); held up there, he climbs partway and comes
   back down again and again (the camera swaps as he climbs). The only
   item box spawned on the way is style 1 (an item, not a save point).
   Room objects place boxes with `obj042SpawnItemBox` (file 8,
   80138F60.c: position in tenths, style in the low half of word 0x14).
2. The Wii (`wii/HARDWARE-TESTS.md`).
