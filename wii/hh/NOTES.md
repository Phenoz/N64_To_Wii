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
pitch and level. Strict mode passes both tests the same. Saving to the
pak from the game and loading it: "Save points" below.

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
- `src/main/80007BD0.c`: the two flat cameras (`dobjCamFrustumLookAtDraw`,
  `dobjCamFrustumAnglesDraw`) call `guOrtho` as `func_80031F84`, declared
  with integers for left, right and bottom, and keep those three floats in
  integer fields: declared as floats. Found 2026-12-23 through the gauge at
  the top left of the screen in play, whose blue ring was missing: a
  `N64RT_DL_TRACE` showed its camera's projection all zeros. The float
  wrappers need the function's body among the game's sources, and guOrtho is
  the library's; gen_float_wrappers.py now stops on such a declaration
  (`LIBRARY`). These two calls were the only ones.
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
  2026-12-23: 22 more, found by `--aliases` (the N64 build's symbol table):
  calls through an address name (`func_801C4908`, `D_80130E34`,
  `D_801CE1C8`) whose definition has another name (`objTurnToPoint2`,
  `camProjectScreen`, `efSpawn`). Matched by name only, they had no
  wrapper, and neither the check nor the generator saw them. The save
  point's walk-in turned the hero toward the booth with its position
  passed as integer bits: he stopped in the doorway and the save never
  came (tests/README.md). Now 125 wrappers. static_checks.py's param-type
  still matches by name (or `__asm__` label) only.
  2026-12-27: 8 more, which nothing had seen. **`objIsPlayerNear` takes its
  distance as an s32 (the bits of a float) and every caller passes an f32**,
  so on the Wii it compared with whatever r4 held and never found the hero
  near: nobody could be talked to with A (the man with the Code Key behind
  the first door), and no wall panel, sign or event trigger
  (80135980.c) ever answered. The story ended at its first gate. Its
  definition is in the old style (`s32 f(a, b) T *a; s32 b; {`), of which
  this decomp has 104 and which neither the generator nor the check read;
  both do now. The other two: `efSpawn` and `efSpawnColorFade` under names
  the symbol table marks as data (OBJECT), a battle item's effects spawned at
  a junk place. Now 133 wrappers. Every declaration with a float that still
  finds no definition was listed: only the library's, all right. Tests
  `opening` (nothing poked) and `panel`.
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
- arg-count again (2026-12-26): static_checks.py had reported only the first
  such call of each file and function. Counting them all gave 128 more: 84
  settled by argregs.py, the rest read from the original's machine code
  (the list by hand at the end of `argfix.txt`; six need nothing). They
  were real: seven `motionModel...` functions (set, read or turn a model's
  place) called without their model were compiled to `return 0`,
  `efKind45Main` to a certain crash, the script runners of ten objects and
  the lights of rooms 74 to 77 read whatever the register held, and the
  computer opponents' choices of evasion and attack were made from it.
- Calls through tables of handlers (2026-12-27, `wii/tools/ptrcall_check.py`):
  doors, items, item boxes, effects (`obj054Run`), sounds and the motions of
  models call the handler for their kind without the object it takes. The
  original left it in a0; here it was still in r3 by luck, which another
  compiler version or option could have ended. Passed now (end of
  `argfix.txt`, which can also change a pointer's declaration).
- **Numbers passed where a struct is taken by value** (2026-12-27): the
  same register on MIPS, but the PowerPC passes a struct by address, so the
  number was used as one. `itemLoadModel` (the item's model as a character
  gives the hero item 0x27, behind the first door of the first room, or as he
  takes something from an item box; the 20 boxes in the rooms' lists are all
  save booths, so only the first happens in the game) read
  address 3 + the item, `dobjCreateSprite2Tex` (VS Mode's stage select)
  address 0x2006: nothing is there on a real Wii, which stops at such a read
  where Dolphin logs it and goes on.
  `picDecode16` (16-bit compressed pictures) took the data's first word for
  its address. All three take the number under `TARGET_WII`; tests
  `opening`, `pickup` and `versus`. `../bt2/gen_float_wrappers.py` stops the build at such a pair
  now.
- two-names (2026-12-21, 33 at first): four fixed in the patch (writes
  under one name, then a read or another write under the other, with no
  call between); the rest are safe shapes, listed in checks-reviewed.txt.
  All reviewed arg-count calls were checked again against their callees:
  `battleSetHitReaction` was the only wrong one.
- To review: short-array (6; the build has
  `-fno-aggressive-loop-optimizations`, which covers loops), placement (3,
  `__osPfsInodeCache*`).

## Save points (2026-12-23, tests `savepoint` and `loadsave`)

The game saves only in a save point's booth: an item box of style 2,
which the hero walks into (`playerCheckNearItem`, then `savePoint*` in
file 56). A box's style is the high half of its room placement's word
0x18 (`itemObjSpawnBox`'s last argument; word 0x14 holds its id and
item). The first save point is in room 10 (id 0x8002), then rooms 15, 17,
40, 46, 50 and on; a new game starts in room 0. The current room is the
u16 at gGameWork+0x2E (`D_801BBC1E`), written once a room has loaded; a
change is requested with `roomRequestChange` (gGameWork+4, the room to
go to). Cutscenes exit to `gDemoExitRooms[demo]`.

## The crash in the title's fight demo (2026-12-23, test `fightdemo`)

Left alone, the title plays the intro movie, comes back, and plays a
recorded fight; the game crashed as that fight began (DSI, PC 0x81610010,
on the Wii and in Dolphin alike). battleCreateCpuObjects (80228C20.c)
gives each enemy's AI descriptors by address; for enemy 0x29 the decomp
writes them `obj049WaitCueCamLine208 + 0xDC`: file 15's function that
starts nearby, while in a fight file 12 is loaded there and has the
descriptors. The Wii added the offset to its own copy of the function, and
an object got PowerPC instructions as its routines.

- hh_fix.py turns "a function's name declared as data, plus an offset"
  into the N64 address. Also `fxPoolType20Step + 0x30/0x50/0x60`
  (8021D8D0.c: file 57's motions at a fight's end) and eight in the
  cutscene files 35, 36 and 39 (already right through the linker).
- Enemy 0xF5's start routine is called `demoSoundInitHook`, a cutscene
  function at the same address: the Makefile gives that call its address
  name, as the other enemies' have. No test has this enemy.
- How they were found: relocations against functions with an offset
  (`readelf -r`), and names one overlay uses from another that is never
  loaded with it (file 11 from 15, 56 and 100).

The release and the test build now have a link directory each
(build/link, build/link-test): with one for both, a test build made right
after the release was the release again, and a card's batch of 2026-12-23
ran the plain game, without scripts or logs.

## Creatures beaten, for Battle Mode (2026-12-24)

`battleSaveResults` marks the creature of each fight won, which opens it in
Battle Mode's Creature Battle: `1 << (id + 0x18)` and the like into six bytes,
counts from 32. MIPS reads those as 0 up; the PowerPC gave 0, so only
creatures 0-7 were ever recorded. `wii/tools/shift_count.py`, last in the
compile rule, masks all counts. Checked by running the compiled function's
code for ids 0-47 (before: 0-7; now: all but 38, which the game leaves out)
and in the game: test `winfight` makes the title's recorded fight one of the
story's and wins it against creature 11; both sides set the same bit. A save made before keeps its gaps: a creature
beaten again is recorded.

## Reads and writes past a function's own variables (2026-12-26)

`wii/tools/bounds_check.sh hh` (GCC's analyser) found nine functions that
lean on how the N64's compiler laid out the stack; all fixed under
`TARGET_WII`:

- A later argument read by stepping past an earlier one. The N64 passes
  arguments through neighbouring words of the caller's frame; the Wii has
  them in registers. `itemMenuGridIndex` (the row of the item menu's cursor:
  GCC read the column twice, so the row was ignored and item `5 * column`
  was shown and used; test `items`), `modelPlayVoice`
  (which cry or shout the kinds from 0x24 up give), `camera_changeEX`
  (whether the camera's speed had changed), `demo27Sprite1139Create` (six
  values of a sprite in cutscene 27).
- A store past the end of a local structure, where the N64 puts an argument
  back in its own place: `dobjCreateSpriteLocal`, `battleDownMarkAddSprite`.
  Here it overwrote whatever the frame had there.
- A structure copied into a shorter variable: `battleUnk52LevelBonus` (25
  words into 24), `obj078ChildAInit` (a descriptor's 4 words into 3),
  `obj035Motion` (its argument kept behind a local of 16 bytes).

## Room two's haze and the ladder (2026-12-27)

- The room's haze (`obj004Main`, 801E4AA0.c) went wrong: the function takes a
  structure holding its list of children, the object system passes the list
  itself. The same register on the N64; on the Wii a structure goes as the
  address of a copy. The patch takes the list.
- The light on the wall was drawn over the ladder in front of it. A light is a
  decal, and the runtime let decals through at too great a distance from their
  surface; it follows the N64's rule now (`decal_reach`, `gfx_f3dex2.c`).
- One variable under several names: `hh_fix.py` gives those of the same type
  one name before GCC sees them. What it cannot see (one name through a
  pointer or a macro) the shadow check finds: the play clock's minute
  (`mainGameFrame`: `D_801BBBFC` is `gGameWork + 12`) came a frame late.

## Negative numbers into unsigned (2026-12-27)

IDO turns any negative float into all ones when the target is unsigned; GCC on
the Wii keeps the low bits of the negative integer. `obj018Pulse` (files 13
and up) sets a colour to `(u16)(u32)(sin(a) * 40.0f) + 0x96`: on the N64 it rests at
0x95 for half of the wave, here it went down to 0x6E. The build's last
rewriting step, `wii/tools/ido_unsigned.py`, gives every written-out cast the
original's rule. The conversions without a cast are listed by
`wii/tools/number_check.sh hh`: one, `efLerpU8` (a colour between two others,
which overshoots in the fights), has the cast in the patch now.

## The VS menu's coloured box (2026-12-27, tests `versus` and `vsmenu`)

When a fighter is chosen a coloured line moves up the body, which appears
behind it. The game draws a box around the fighter as a decal, so that it shows
only where it meets the body, and a second, invisible box that writes depth and
so hides what has not appeared yet. The port showed a solid block of colour and
the whole body at once. Two rules of the N64 were missing in the runtime:

- A decal is drawn within its reach on both sides of a surface, not only in
  front of it. The GPU of the Wii has one depth test only, so this takes a
  second pass; Hybrid Heaven alone asks for it (`n64rt_decals_both_sides`,
  `hh_stubs.c`). Its frame buffer has an alpha channel for that, with six bits
  a colour instead of eight. The reach is judged by a triangle's middle corner:
  with the nearest one the line went across the whole box.
- A blended surface that writes depth writes it where it is fully see-through
  too (all games).

## The function check (2026-12-27)

`wii/tools/shadow/shadow_check.py hh` compares 458 functions on real frames
and, with `--frames 1 --fuzz 60`, 4,401: none differs. With made-up arguments
4,396 get through and 65 differ in some calls, all read: values the game never
has. The rest of the 15,736 names are data, short pieces of other functions or
wait for something the check cannot give them.

## One place under two names, second part (2026-12-27)

`wii/tools/shadow/alias_check.py` looks at the Wii's own code instead of the
source. It found three places where GCC read a variable before writing it
under its other name:

- `motionGetLength` (`8000DDB0.c`): `D_800631EA` is a field of
  `gMotionHeader`, which is loaded just before. Every motion got the length of
  the one loaded before it (the scripts of the wire puppets and the computer's
  fighters, the grapples).
- `colPointTestMovingCore` (`80108280.c`): `D_801BBF64/68/6C` are `gGameWork`'s
  `f374` to `f37C`, the point of a hit: the distance to a hit on something that
  moves was measured from the hit before.
- `obj046Main` (`801C8060.c`): the speeds of a cutscene's camera,
  `D_801E4060/4064`: last time's instead of 1.0.

`cam_free2_main`, the developers' free camera, has some thirty more names for
one structure; it is never started and is left as it is.

## 8 and 16-bit results and arguments (2026-12-27)

Many files declare a function otherwise than its definition: 63 such results
and 919 arguments. IDO's functions cut their own narrow parameters down, and
GCC on the Wii relies on the caller to have done it; `narrow.mk`
(`wii/tools/narrow_calls.py`) cuts each at the call while the game is built.
IDO's callers use a result as it is in the register, whatever they declared
(`s8 randInt()` gives 0 to 199 in a sum, `fxType3Init`), so there the step
only makes the declaration an `int`. None is known to have shown.

## Next

1. The Wii (`wii/HARDWARE-TESTS.md`).
