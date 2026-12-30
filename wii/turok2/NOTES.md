# Turok 2: Seeds of Evil: porting notes

Decomp: github.com/mgrz18/turok2-decomp, commit 0e190001 (2026-12-05),
CC0. Version: US 1.0, SHA-1 fb0400f21e3f043939ab56500c7b12a3231006f1,
32 MiB, cartridge ID NT2E. It was never on the Wii's Virtual Console, which
is why it is next (DECOMP-SURVEY.md). The decomp is cloned to
`turok2-decomp/` (git-ignored), with `lib/ultralib` (decompals) as a
submodule.

Status (2026-12-06): with the US 1.0 ROM (all 25 layout sections match) it
runs in Dolphin through the legal screen, the Expansion Pak screen, the
Acclaim logo, the Iguana intro (3D), the title and into the attract demo in
a level, with a minute and more of no crash. Compared with the original
(tests/README.md): the boot matches it through the Acclaim logo and its light rays (below);
from there the intros run a few frames apart as the clocks differ. The
title menu, Options, Enter Cheat, and a new game through the intro
cinematic into the first level, walking and firing there, match it too,
and so does the attract demo, its enemies included (fixed: below). Not
tried on a Wii yet.
Since 2026-12-21 the tests also cover saving to the Controller Pak and
loading, five later levels, two fights and two players in split screen,
all matching the original but the two-player spawn points (below, "Tests
of 2026-12-21").
The Rev 1 ROM (SHA-1 a86af6c2...) differs in 20 of 25 sections and does not
run.

Test builds have no Controller Pak unless the script says `pak`; without
one the game stops at its "Controller Pak not found" notice (right).

## Intake (PORTING.md, step 0)

| Question | Answer |
|---|---|
| Complete? | Yes: all C-origin code matched (2,531 engine + 1,311 VM-module functions), `make verify` passes the SHA-1. No INCLUDE_ASM. 52 documented FAKEMATCH files. The 274 `.s` files are hand-written asm (boot, TLB, RNC unpacker, libultra `.s`) and "stray" words splat cut as functions; none is needed (the RNC unpacker has a C version in `port/assets/rnc.c`) |
| Graphics microcode | F3DEX2 NoN fifo 2.05 (`gspF3DEX_NoN_fifo`) and L3DEX2 for lines: the game writes F3DEX2 opcodes (`include/gbi_t2.h`: G_VTX 0x01, G_TRI1 0x05). The runtime's default decoder, so nothing to declare |
| OS layer | libultra (ultralib 2.0I submodule; 53 modules stay the game's C), replaced by the runtime. Eight threads: idle (spins), main, scheduler (`__scMain`, the game's own), loader, cache, decompressor, audio manager, VM pager |
| Audio | libaudio's `alSyn*` with `aspMain` (ABI1): `audio_naudio.c` |
| Saves | Controller Pak (`osPfs*`, its own pak menu) and the Rumble Pak (`osMotor*`): contpak.c with libultra's pak code, as for Snowboard Kids. The new Rumble Pak support applies |
| Memory | Reads `osMemSize` (Expansion Pak: high-resolution mode, more memory). Decide 4 or 8 MB when the build exists |
| Overlays | TLB-mapped code and data; see below |
| Compiler | SN64 GCC 2.8.1 (a GCC, so few dialect problems). It is Windows/i386 and not free: the matching build is not needed (below) |

## The TLB ("VM", virtual memory)

docs/VMASM.md and docs/port/RUNTIME.md in the decomp. The engine's `.text`
runs at 0x00200500 (useg, one 2 MB TLB page onto physical 0); its
`.rodata`, data and libultra are in KSEG0 (0x800A51F8 up). The `virtual`
module's code is at 0x00400000 and is paged in from ROM on TLB misses by
`VM_HandleTLBMiss` and the VM manager and reader threads.

For the Wii, as the decomp's own PC port does:
- Link the engine and VM module 1 (`src/us/vm1/`) as ordinary code. Module
  2 (`src/us/vm2/`) is a stale copy nothing calls: leave it out.
- Drop the pager. `VM_Alloc` has two callers, both in CAudioWorld.c: the
  audio bank (ROM 0x1E0000, 0x2F194 bytes) and the sound data (ROM
  0xBE1814, 0x3EA7A0 bytes, about 4 MB). Replace it with a read into
  memory (MEM2 has room) and return that address. The game builds its
  pointers from the returned address, and the Wii is big-endian and 32-bit
  like the N64, so the PC port's byte-swapping and 64-bit fix-ups are not
  needed.
- Function pointers in the game's data hold N64 code addresses
  (0x002xxxxx, 0x004xxxxx): translate them to the Wii functions (a table,
  as for BattleTanx and Goemon). `func_00224D54` passes the raw address
  0x200AE0 as a load callback: check every such constant.

## The Wii build without the N64 toolchain

`versions/port_layout.us.json` (committed in the decomp, written by
`tools/port/mklayout.py`) holds the matching link's sections and 10,971
symbols with their addresses and sizes. The bytes of every loaded section
are the ROM's own (the build is byte-exact), at the ROM offset the layout
gives. So the Wii build needs only the ROM and that file, no SN64 compiler
and no wine. setup.sh clones the decomp at the pinned commit, applies the
patch, checks the ROM's SHA-1, and copies the ROM in (`baserom.us.z64`).

- `gen_layout.py` places variables at their N64 addresses from the json
  instead of an ELF. The initial data comes from the ROM.
- Register pins (`register f32 x asm("$f4")`), empty asm barriers and
  `section(".text_vm")`: compile a copy filtered by the decomp's own
  `port/tools/hostify.py`, as the PC port does (21 of the 122 files have them).
  Define `T2_LABEL_PREFIX` as `""`.
- Not compiled: `libgcc/` (the Wii has its own), `libultra/` (the runtime),
  `HostIo/` (SN debug host I/O).

## Compile check (2026-12-05)

The 122 game files in `src/us/code` and `src/us/vm1`, without libgcc,
libultra and HostIo, compile with `powerpc-eabi-gcc -O2` and the usual
flags (wii/gga/Makefile), with hostify applied where needed. Two files
needed `decomp-wii.patch`:
- CScene.c: `*out++` on a cast (`#define out ((T **) outArg)`). GCC 2.8
  accepted a cast as an lvalue; later GCC does not.
- SpeechPlayer.c: block-scope declarations with other types than the
  file-scope ones further down.

Nothing is linked yet: the runtime's missing pieces show up at the first
link.

## The build (2026-12-05)

`make -C wii/turok2`. The Makefile is Goemon's, with these differences.

**No N64 ELF.** `layout2readelf.py` writes the json's symbols as
`readelf -s` lines for `gen_n64_syms.py` (Goemon's); data names that the
json has as NOTYPE (labels from assembly) become OBJECT when they are in a
data section. Game C defines only about 27 variables, so nearly all data is
the ROM's own bytes at the N64 addresses.

**Memory.** `turok2_entry` (turok2_stubs.c) copies ROM 0x1000.. onto
0x800A51F8..0x80100400 (KSEG0: rodata, data, libultra's data; below that
are the Wii's exception vectors, and the game has nothing there that the
Wii build uses), then calls the N64 `main` (`func_0028D380`), which checks
its marker, clears the BSS (0x800C4000..0x8014A000), and starts the engine.
`N64RT_RAM_SIZE` is 8 MB: the game gets an Expansion Pak, as the
reference runs in Mupen have, and runs in its high-resolution mode (480 x
360) with the Expansion Pak screen at boot. The Wii program is linked at
0x80800000, above it.

**Code addresses.** The game's data holds thousands of N64 code addresses
(handler tables, menus, the VM module's descriptors), in useg: the engine
at 0x00200500, VM module 1 at 0x00400000. `map_code` takes 4 MB from the
top of MEM2 and maps it there with two BAT pairs (0x00200000, 2 MB;
0x00400000, 1 MB; the Wii has eight pairs with HID4[SBE]). It fills the
VM module's area with its ROM bytes (ROM 0x14A000, 0x96000 bytes: its
rodata and data are read in place), and writes a `b` at each N64 function
address to a 16-byte stub (`lis r12; ori; mtctr; bctr`) into the Wii
function. `gen_code_table.py` makes the table from `nm` of the game
objects: 3,186 of 4,307 N64 functions. The others are module 2's copies,
libultra internals the runtime replaces, and seven static functions.
Dolphin accepts the BATs; not tried on a Wii yet.

**The pager is gone.** `VM_Initialize` only clears the pager; `VM_Alloc`
copies the block from the ROM to the virtual address the pager would have
given it (`turok2_vm_alloc`): the audio bank at 0x480000 (its pointers are
relocated to that address in the ROM) and the 4 MB of sound data at
0x4B0000..0x89A7A0. So the VM range mapped is 0x400000..0x8FFFFF: a 4 MB
BAT and a 1 MB one, with the engine's 2 MB, 8 MB of MEM2 in all.

**Audio.** `__amMain` makes audio frames until `osAiGetStatus` says the
audio interface's FIFO is full. audio_naudio.c never said so (its
`osAiSetNextBuffer` refuses a full ring instead), and the audio thread, the
highest-priority one, looped forever: no graphics task ever ran. The
runtime now reports FIFO full once two buffers wait, as audio_abi.c does,
when a game sets `N64RT_AI_FIFO_STATUS` (only Turok 2 so far).

**Picture.** The game sets its video modes itself (`Video_ResizeViMode`):
284 x 222 in low resolution, 480 x 360 in high, each stretched across the
TV (`N64RT_VI_SIZE`). It computes the VI registers from the
mode in `osViModeTable`, which the runtime leaves empty, so the y scale it
gets (0x68B) would size the frame at 392 lines and the picture came out
squashed by 360/392. decomp-wii.patch reports the size the game asked for
(`n64rt_gfx_vi_size(width, height)` after `osViSetMode`, in vm1 and vm2's
copies). The frames' 392 lines also overran the third frame buffer when
read back into memory, onto the heap (CHeap invalid reads, then a crash):
the runtime now reads back only down to the lowest scissor edge of the
display task (`gfx_f3dex2.c`, `taskScissorY1`; 359 lines here). In six
other games the read-back size is unchanged (checked with a log).

**The game's memset, memmove and memcmp** (BinaryRange.c) are left out on
the Wii (decomp-wii.patch): linked, they replaced the C library's for
libogc as well, neither returns dst, and GCC compiled memset's byte loop
into a branch to memset itself, so the first call hung before the
runtime's first log line. The C library's do the same job for the game.

**Sources.** `src/us/code` and `src/us/vm1`, without libgcc, libultra,
HostIo and osPiStartDma (the runtime's), each through the decomp's
`port/tools/hostify.py`, then GCC with `-fgnu89-inline` (the decomp's
`DEFERRED` is `inline`) and the section attributes removed. The RNC
unpacker is the decomp's `port/assets/rnc.c`. Libultra's audio player,
gu and pak modules come from `lib/ultralib`.

## ABI (decomp-wii.patch, TARGET_WII)

The decomp's PC port already fixed where the N64 code relied on MIPS
registers (docs/port/ABI.md, `tools/port/abicheck.py`), under
`#ifdef TARGET_PORT`. TARGET_PORT also means a 64-bit little-endian host,
so the Wii build does not define it; the ABI blocks the Wii needs were
switched to `#if defined(TARGET_PORT) || defined(TARGET_WII)` one by one
(40 of them: float arguments the N64 passed in integer registers, results
read from v0 of functions declared void). Fixed for the Wii only, where
the port's fix is in its host code:
- CPlayer.c: `Sound__Play_Words` is called with the words in a3.
- CAudioWorld.c: `SndQueue_RequeueVoice` and three `SndVoicePool_Stop*`
  calls left an argument in a register; `PlaySoundPitched` returns
  PlaySound's result.
- SndVoice.c, Sound.c: two functions return what the N64 left in v0.
- CScene.c: `CScene__FlushDelayedEvents` gets the scene (it was in a0).
- AutomapDraw.c: `Automap_SetPlayer` takes a float holding an int.
- MenuItem: `Menu_Close` calls the close callback with no arguments; the
  callbacks take (menu, pool).

abicheck on the Wii's preprocessed sources (`clang --target=powerpc`):
no float_int, void_used, missing_args or noreturn_used left. What it
still lists is harmless on PowerPC: struct returns (a hidden pointer, as on
MIPS), structs by value of equal size, narrow returns (GCC extends them in
the callee), float/double. `static_checks.py turok2`: 43 findings, all
reviewed (checks-reviewed.txt; most are the N64 side of the port blocks).

## Timing against the original

Script frames are `gFrameCount` (0x800B6D18), one per frame the engine
draws. Two things differ from Mupen, neither a port bug:
- The boot Controller Pak check waits out a timer that counts retraces.
  The original's first frames take 48, 48 and 17 retraces in Mupen (loading
  and probing the pak), so the timer ends by frame 5; the port draws them
  in 1 to 3 and waits about 120 frames. The original also reaches the legal
  screen 14 frames later. `tests/boot.txt` pokes both timers so the two runs
  line up.
- In the cinematics the game's step is the time from `osGetTime`. Mupen's
  count runs 3.8% fast against its retraces (0.519 of a unit per two
  retraces, where a real N64 and the Wii give 0.500), so the original's
  intros run ahead: 12 frames by the Acclaim logo's flash (frame 800), 30
  by the end of the Iguana intro.

## The Acclaim logo's light rays (fixed)

From frame 592 to 614 the original shows purple light rays fanning over
the logo; the port drew nothing there. The logo's animation fires impact
events, which `gImpactEventHandlers` (0x800AD080, 34 entries of handler
and flags, in the ROM's data) dispatches with the event's 8-byte value
passed as a struct (`M04Part`, `ResourceManagerState`). Several handlers
declare that last parameter as an `s32`. On MIPS the struct's first word
arrives in that register, so it worked; on the PowerPC a struct passed by
value is a pointer to a copy, and the handlers read the address:
`ImpactEvent_SpawnParticle` asked for particle type 0x9206xxxx and spawned
nothing. Under `TARGET_WII` the handlers that read the value (PlaySound,
SpawnParticle, SetWeaponFirePos, SetHotPoint, ClearHotPoint, AIStartSound)
take `CImpactEventWords` and use its first word. Frame 600 now differs by
4 instead of 38. The ABI check could not see this: the handlers are only
called through the table.

## The menu letters' stripes (runtime, fixed)

The menu letters had dark lines across them. Their combiner shades the
glyph with a second texture (`(ENV - PRIM) * TEXEL1 + PRIM`), a 16 x 16
4-bit tile declared with a line of 0. On the RDP a line of 0 makes every
row read row 0, one shade per column; the runtime took a line of 0 as rows
packed at the texture's width and read the pattern's other rows.
`gfx_f3dex2.c` now decodes such a tile as one row. In a sample of eleven
games on the current runtime (a menu or level test each) no other game
draws such a tile.

## The invisible enemies (fixed)

In the attract demo the enemies never appeared and never attacked (the
original's player is down to 59 health by frame 2250; the port's kept
100). They were there: active, in the scene's lists, but their AI's
animation id was 0x6284 with no animation found (index -1, flag 1 set),
where the original had 0x53a2. A mode row's animation word
(`CAIModeInfo.unk_10`, read by `CAI__UpdateModeAnim`) is an id, a picker
function or a table, and `IsCodePointer` tells a picker by its address:
within the engine's code from `CList__Construct`, or VM module 1's from
`Automap_RevealRegion`. In the Wii build those two symbols are the Wii
functions, but the word, from the game's data, holds the N64 address
(0x002xxxxx), so the picker was taken for an id: its low 16 bits.
`BinaryRange.c` now tests the N64 ranges (0x00200500 and 0x00400000, from
`versions/port_layout.us.json`) under `TARGET_WII`. Every actor whose mode
table picks its animation with a function was affected, in every level. No
other range test against a function symbol is left in the decomp.
With the fix `attract` matches the original (diff 1-7, was 16 from frame
2100) and `newgame` comes closer (2-6); in `boot` the Acclaim logo's rays
now turn purple a few frames after the original's (frame 600: 24, 605: 8),
the clocks' difference, which the wrong animation had hidden.

## No sound (Wii and Dolphin, fixed 2026-12-07)

Three faults on top of each other; the port's audio now matches the
original's (the same tones and levels in the newgame test from 18 s on).
- The audio manager (`__amMain`) makes a frame each time the audio
  interface's interrupt arrives (`osSetEventMesg(OS_EVENT_AI, ...)`); the
  runtime never posted it, so only two frames were ever made. The runtime
  now posts it as each buffer plays (`N64RT_AI_FIFO_STATUS` games).
- Wave table bases are offsets from `gAudioRomBase`, which the game's own
  `__amDMA` adds: `N64RT_SAMPLE_BASE=gAudioRomBase` (Makefile) makes the
  mixer add it too.
- CAudioWorld.c declares `alSndpSetPitch(void *, s32)` and passes the float's
  bits; libaudio takes an `f32`, which the PowerPC passes in an FPR, so every
  effect played at pitch 0 (silent). Under `TARGET_WII` it passes the `f32`.

## GPU lockup in the Port of Adia (Wii, 2026-12-07; most likely fixed 2026-12-11)

After some minutes of play the Wii's log had "GPU lockup" at frames
4647-4651 (GP FIFO underflow) and then the fatal stop. Not seen in Dolphin.
The hang report now names the draw whose command range holds the GPU's read
pointer (its texture formats and sizes, fog, depth and wrap settings) and the
16 draws before it; the next run on the Wii should say which draw it is.

It has not come back, and it fits the fault fixed on 2026-12-11 (commit
bde5803): the GPU's command FIFO was in MEM2 and cleared through the CPU's
cache without a flush, so after a lock-up's reset old cache lines were
written over new commands, which gave bursts of lock-ups a few frames apart
(here five in five frames). Turok 2 was one of the six games it hit. Of the
twelve Wii logs since (2026-12-22), one runs the Port of Adia to frame 4350
and none has a "GPU did not finish". Not proof: no run has played the level
by hand for as long as that first one. Left to do: a long hand-played session
there on the Wii, with a look for `n64rt-log.txt` afterwards.

## Tests of 2026-12-21: saves, later levels, fights, two players

Eight new tests (tests/README.md), all passing in Dolphin with clean logs.
How they reach their scenes:
- **Saves.** A save portal is a warp to 999 (`CScene__UpdateWarp`: the
  save room's cinematic, then its menu). `save` asks for it by poking the
  scene's warp request (`m_WarpTime`, `m_WarpFade`, `m_WarpID`,
  `m_WarpState`, as `CScene__RequestWarp` sets them), saves to the pak,
  quits from the pause menu, and loads the note from the title. The level
  stays dark after the save room on both sides.
- **Later levels.** The cheat menu's last line warps to any level whose
  key is set: a poke of `unlockedCheats` (0x07FF0000) sets them all and
  puts Cheats on the title menu. Each level opens with a cinematic of many
  cuts (one cinema load each) whose length differs per level; play starts
  when the cinema's `restored` word turns 1 (`gCinemaPlayerP` 0x80130760
  + 0x4C, the same address on both sides). The runner's `sync` gained
  `from <frame>`: the word is cleared at the warp and watched from there,
  since the boot's cinematics set it too.
- **The clock.** Cinematics step by `osGetTime` (`CEngineApp__Update`:
  `gFrameIncrement = elapsed` while a path plays); play steps by retraces.
  Mupen's clock runs 3.85% fast against its frames, so the new script
  line `refclock` runs the port's at the same rate (test builds only). All
  the tests use it; the boot's Iguana intro now matches (diff 6, was 35).
- **Fights.** Hive of the Mantids and the Blind One's arena: the same
  hits on both sides, a frame or a few apart. Seeding the random numbers
  at the start of play changed nothing.
- **Two players.** With two controllers Multi is offered; players join a
  deathmatch with START, and the view splits. The players' spawn points
  come from the arena's load, which shuffles them with the game's random
  numbers (`CScene__FindWarpDests`, `CList__GetRandom`; the join's own
  warp is skipped, `m_bStreamAll`). The seeds agree on both sides up to the
  load, then the port has made 8 more draws (129 against 121 over the
  load's frames; 12 a frame on both sides after it), so the players start
  elsewhere. Holding the seeds through the menu does not change it: the
  extra draws are inside the load. Solved 2026-12-25: player 1's spot is
  one draw modulo the arena's 7 points. With the seed set just before the
  load the original (12 seeds measured) picks with its 9th draw and the port
  with its 7th: two camera shake draws fall before the pick on one side and
  after it on the other. The pick itself is the same code on the same list:
  with a seed whose two draws agree (`12345680`, `multi`) all players start
  where the original's do. Not a fault.

## Holes in walls seen from very close (fixed 2026-12-24)

The game's microcode does not clip at the near plane: what lies between the
eye and that plane is still drawn, at the nearest depth. The runtime cut it
off, which left holes in walls seen from very close. Built with
`-DN64RT_UCODE_NON` it draws that part too (`at_near` in gfx_f3dex2.c and
gfx_gx.c). `newgame`, `river`, `hive`, `lair` and `boss`
pass with it.

## The decomp's own PC port: its fixes, for the Wii too (2026-12-26)

The decomp has a PC port, whose changes sit under `#ifdef TARGET_PORT`, which
the Wii build does not define. Most are for 64-bit pointers and little-endian
data and mean nothing here; the ones below repair something the Wii build got
wrong too, and are now on for `TARGET_WII` as well:

- **The light on every actor** (CScene__ComputeLights). The ROM reaches
  `dirs[]` as `w + 128`, because its compiler puts the one array right after
  the other on the stack. GCC does not, so the port read other stack words as
  the lights' directions, and actors came out lit at random: seen as a box in
  the Port of Adia, black in the original and light grey here (test
  `walk-adia`, 3790). Now it is black on both sides.
- **The weapon wheel with 19 weapons or more** (CBarrel__Fill): two rows of
  24 slots written into an array of 36, over what follows it, and 48 entries
  put into 36 on the stack of CBarrel__DrawRing. A crash waiting to happen
  with the all-weapons cheat and the wheel turned by buttons (test
  `weapon-wheel`: the stick's wheel, every weapon owned).
- **A shot's hit flags**: most effects have no extra impact event (0xFFFF),
  and the code looks it up in a table of 34 all the same. The N64 finds
  0x00C800FF there each time; the Wii has something else at that address. The
  bosses' hit boxes depend on it.
- (Not from the PC port, found 2026-12-27 with `wii/tools/ptrcall_check.py`:)
  MenuItem_GetBindingValue and MenuItem_SetBindingValue ask the item where its
  value is without saying which item. The original left it in the register,
  and here it was still there by luck; now it is passed.
- **Where an alerted enemy turns to** (EnemyAI.c, AlertPointAngle,
  2026-12-27): the N64 build passes the point as three floats to a function
  that takes a struct by value, the same registers there; on the Wii the
  function read an address left in the register instead, and the enemy turned
  towards a random direction. The PC port's way, the struct itself, is on for
  the Wii too.
- Three guards against endless loops and empty pointers: Menu_MoveCursor
  (a save portal's menu, its "health" taken), RumbleMenu_Play (no player yet),
  an actor without its intelligence record (GameObject_IsSolid,
  try_jump_250EC0).

Looked at and left alone: the stack-depth checks in the region walks
(MAIN_STACK_GUARD, never true here: the game's stack is 128 KB, the N64's 32).

## The function check (2026-12-27; PORTING.md, step 3)

689 functions run beside the original's in frames of the tests, none
different. Made-up calls reach 2,837 of 3,193; what differs there are the
port's own guards (the weapon wheel's 36 slots), the TLB module the port does
without, and values the game never has.

## 8 and 16-bit results and arguments (2026-12-27)

A function that gives a `u8` or `s16` leaves the rest of the register as it
is: its compiler (a GCC) let the caller cut the result down, by the caller's own
declaration, and the function its own narrow parameters. GCC on the Wii relies
on the other side having done it, and where a file declares a function
otherwise than its definition nobody does. 6 such results and 32 arguments
in the source here; `narrow.mk` (`wii/tools/narrow_calls.py`) cuts each at the
call while the game is built. None is known to have shown.

## Next

1. On the Wii: the BATs, the 8 MB, the frame rate; the new tests
   (HARDWARE-TESTS.md).
2. Done 2026-12-26: the first level walked from its start to its end, every
   part of it in order (`walk-adia`). The keys, the gates and the worlds'
   ends: `keys` and `level-ends` (2026-12-25).
   2026-12-28: the other five worlds the same way (`walk-river`,
   `walk-marshes`, `walk-lair`, `walk-hive`, `walk-ship`): all 167 of their
   warp points, no faults.

## Speech (2026-12-29)

The voices of the cutscenes are in Acclaim's own compressed format (Huffman
codes and an inverse MDCT; wave table type 2). On the N64 the game unpacks them
while the synthesizer plays (`alAdecPull`); the runtime's mixer skipped them
without a word. It now takes them block by block from the game's
`adecNextFrame()` (`N64RT_STREAM_NEXT`, `N64RT_STREAM_LEN` in the Makefile).
Test `newgame` with `AUDIO=1`: match 0.89, no window marked.

## Gaps in the sound with four players (2026-12-30)

`speed-4p+240p+60fps` on the Wii: 38 to 60 gaps in each 4 seconds of a match's
first 12, up to a fifth of the sound (17,000 to 27,000 of 128,000 samples). The
game makes sound until the audio interface is full (`__amMain`), which was "two
of its buffers" whatever happened (`N64RT_AI_FIFO_STATUS`), so the runtime's
reserve (`aiReserve`, ai_fifo.h) never reached this game; its sound thread
waits up to 27 ms while a frame and its in-between picture are drawn. The
reserve now counts there too, once the sound has run dry.
