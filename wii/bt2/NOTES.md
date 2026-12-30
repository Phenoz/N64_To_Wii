# BattleTanx: Global Assault: porting notes

Decomp: github.com/TheGh0stShip/BattleTanx-Global-Assault, commit a743d7b
(2026-10-30), GPL-3.0. Version: USA Rev 0 (`NBQE`), SHA-1 805248fb…, 8 MiB.
The user's ROM is in the repo root; the decomp is cloned to `bt2-decomp/`
(git-ignored).

Same author and build method as BattleTanx (`wii/bt1/NOTES.md`): one
function per file, each matched against the ROM, with no linked ELF. The
same-address image plan there applies here unchanged. Do BattleTanx first.
Global Assault reuses its engine, so most fixes should carry over.

Boots to the title and the intro in Dolphin (2026-11-30); see Status.

## Intake (PORTING.md, step 0)

| Question | Answer |
|---|---|
| Complete? | Yes: 1,879/1,879 functions (README). 1,203 C files in `src/code` |
| Graphics microcode | F3DEX2 ("F3DEX fifo 2.07"): the runtime's main one |
| OS layer | libultra in C, replaced by the runtime |
| Audio | libmus (`src/libmus`, the MusPlayer) on n_audio (`src/n_audio`): both C. The runtime has the n_audio synthesizer (`n_alSyn*`); build libmus from the decomp |
| Overlays | None: one code segment at VRAM 0x80071000 |
| Memory | 4 MB; BSS runs to about 0x80400000. The decomp says the Expansion Pak is used only by the debug monitor's address check (`docs/NATIVE_PORT.md`) |
| Saves | Controller Pak, Rumble Pak |

## Existing ports

The decomp's author has a PC port
(github.com/TheGh0stShip/BattleTanx-Global-Assault-PC-Port). It is a static
recompilation (N64Recomp with RT64), not a build from the C, so it does not
help with the native build's memory layout. Its `docs/NATIVE_PORT.md` lists
the same runtime boundaries the n64rt runtime already covers.

## Differences from BattleTanx's build (checked 2026-11-30)

The decomp is further along than BattleTanx's: `config/us/symbol_addrs.txt`
has 2,211 named addresses (libultra's boot variables included), and
`unit_data.tsv`, `unit_rodata.tsv` and `unit_bss.tsv` give each unit's data
address and size. Those replace `data_addrs.py`'s offsets-from-the-ROM
method; `recomp_function_boundaries.toml` is there as in BattleTanx, so
`gen_syms.py` and the trampolines carry over. Start from `wii/bt1/` once
BattleTanx plays.

## The build

As BattleTanx's (`wii/bt1/NOTES.md`): the code segment's image at its N64
addresses (ROM 0x1000-0xB7E30 -> 0x80071000; the BSS 0x80127E30-0x803B17B0),
trampolines at every N64 function address, the program above 0x80400000.
Shared with BattleTanx: `../bt1/gen_syms.py` (now with an aliases file).
Differences:

- **Sources**: the units `config/us/splat.yaml` lists (src/code also holds
  superseded copies under unknown/ that define the same functions).
- **Data**: `data_addrs.py` reads `unit_data.tsv` and `unit_rodata.tsv`
  (unit, VRAM, size). Names that state their address (D_8XXXXXXX) are
  believed over their offset in the unit. 369 variables placed, each
  checked against the ROM; rejected (keep Wii addresses, not fatal):
  gRaceStateUnknownF22C (no users), xprintf.c (not built).
- **Names**: functions are defined under descriptive names in files named by
  address (8007D884.c defines Steps_InitStep_Leg; callers say
  func_8007D884). `gen_aliases.py` maps each address-named file's first
  function to func_<address>, and other names to their address from
  symbol_addrs.txt or LDSYM comments. A name typed as a function there is
  never given its N64 address (memcpy's replaced the Wii's for the whole
  program); nor are the runtime's microcode markers (gsp*).
- **Microcode**: F3DEX2 ("F3DEX fifo 2.07"), which the decomp names
  gspF3DEX_fifoTextStart; renamed to bt2_ucode_text in the Makefile so the
  runtime does not take it for F3DEX 1.x.
- **Audio**: libmus on n_audio, the runtime's synthesizer in classic mode
  (as Snowboard Kids 2): `n_alAudioFrame` forwards to the runtime's
  alAudioFrame; the n_alSyn* calls made by address map to the runtime's
  (bt2.ld); synthesizer internals libmus refers to are stubs.
- **libultra**: the scheduler (sched.c) and the Controller Pak's file system
  are built from the decomp; printf comes from the Wii's C library.

## MIPS assembly translated (decomp-wii.patch, TARGET_WII)

41 files had MIPS assembly: whole functions as top-level __asm__ blocks
(the decomp's "transitional exact reconstructions") or asm statements
inside C (indexed table loads, register moves, branch-likely schedules).
Each has a C version beside the original. Points that needed care:

- Delay slots: a branch's delay slot runs whether or not it is taken
  (`beq`, `bnez`, `j`); a branch-likely's (`beql`, `bnel`, `bc1tl`) only when
  taken. func_800C21AC / func_800C2218 set their result in delay slots, so
  the value each test returns is the one set before it.
- Floats passed in integer registers: func_8009F444 takes its scale as bits
  (mtc1 from $a2; its caller declares s32); func_80083028 passes 400.0f as
  bits to func_80088ABC, which takes s32; func_80085C30 passes 5.0f's bits
  to func_8009DAB0, which takes f32 (so the Wii version passes 5.0f).
- Some translated files are superseded by others in splat.yaml (unknown/
  8009B35C.c ...): harmless, not built.

## Busy waits (as BattleTanx's)

func_80079FF0 (the graphics thread's ready flag), func_8007A818 (a free
frame-buffer slot), func_80097844 (the previous audio task taken; the decomp
spins on a local copy, `pending`, which never changes). func_8007BCF0's
`while (1)` behind D_80224B40 is a deliberate stop, left alone.

## Status

- [x] Builds and links (2026-11-30).
- [x] Boots: legal screen, title, the intro story with its 3D scenes and
      captions, 30 frames a second.
- [x] Floats passed as integer bits, as in BattleTanx but too many to fix
      by hand (26 functions, 63 call sites, 31 of them for func_8009EFD4,
      the x/y/z transform helper): `gen_float_wrappers.py` parses every
      built file's declarations (preprocessed with TARGET_WII), takes the
      one with a body as the definition, and for each file declaring a
      float where the definition has an integer (or the reverse) writes a
      wrapper with that file's signature that converts the bits; the
      Makefile compiles that file with -D<function>=<wrapper>
      (build/wrappers.mk). Only valid for arguments MIPS passes in integer
      registers, which is the only way two such declarations can both
      match. Not handled: doubles (func_800EC790 from tank_fire_weapon),
      and calls through unprototyped declarations (`extern void f();`).
      With them the intro's world draws (buildings, ground, the bridge).
- [x] Test clock: the scheduler's retrace count at 0x80222B18
      (0x80222930 + 0x1E8, as BattleTanx's), counted at controller reads;
      `attract` test.
- [x] The intro's scenes were darker than the original's (2026-12-05):
      no directional lights, only the ambient one. Each frame the game
      builds one light setup per area of the level and then the list with
      its two directional lights (func_800A9F10, func_800A9D78, called
      first in every frame). The decomp declares the areas as
      `AreaLight areas[1]` in `LightSet D_80236B20`; GCC, knowing the
      object's size, took the loop over the areas to run at most once and
      dropped everything after its first pass, the call that adds the
      lights included. Found with `RT_EXTRA=-DN64RT_DL_TRACE=2000` (no
      `dc0806`/`dc0809` light loads) and peeks of the display lists in both
      runs (the original's frame starts with `de000000 8019cf40`, the
      light list). The game is now built with
      `-fno-aggressive-loop-optimizations`; that changed 24 functions
      (`wii/tools/objdiff.py`), among them the player and view setup, the
      world loader and model drawing. The attract test's frame 2000 (the
      only scene both runs show at the same moment) went from 9.6 to 4.4.
      Every game but the three with a pinned runtime now builds with the
      flag (it changes 20 to 98 functions in each); the regression set (one
      test per game) passes with the same scores as before.
- [x] Why the port reaches the title "later": not a bug. The legal and
      title screens advance by elapsed time (osGetTime; D_803A5948 is the
      frame's length in 30ths of a second), while the test clock counts game
      frames. At the same frame (peeks at 0x802195C0 and 0x803A5938) the
      original's step is about 1.04 (20 frames a second here: its RDP takes
      longer than a retrace) and the port's 0.77 (30 a second: tasks finish
      at once), so the port needs more frames for the same seconds. In real
      time they agree; on a Wii the port simply draws more frames. The
      attract test therefore compares different scenes; comparing the intro
      needs a static moment or a time-based clock.
- [x] Menus and a battle (`battle`, port only, 2026-11-30): the Controller
      Pak notice (B: play without saving), Game Setup, the campaign story,
      the first mission (SF Airport, "Destroy all invading tanks"): the
      level, the tanks, the HUD and minimap draw; firing kills enemies.
- [x] Two players (`versus-2p`, port only, 2026-11-30): Game Setup with
      Players 2 (the game counts both controllers), the co-op campaign in
      split screen, both tanks moving and firing. Port only: the reference
      emulator's intro runs at a different speed, so the same retraces land
      on other screens. The menu needs presses of about 6 retraces: 3 are
      missed, 12 step twice. Battlelord (Play Mode) also starts and plays.
- [x] Four players (`versus-4p`, port only, 2026-12-25): Deathmatch on SFO, all
      four choosing, driving and firing. The screen in quarters, log clean, 30
      pictures a second in Dolphin (as with one and two players).
- [x] Every campaign mission (2026-12-17, `campaign-*`, port only, made by
      `gen_campaign_tests.py`): the other 18 missions started as a mission
      password would (gMissionSelectionState at 0x80125548 = {list entry,
      Tank Bucks, ...}; the second word must not be -1, and is the starting
      Tank Bucks: 0 gives no tank and an instant DEFEAT). Each shows its
      briefing, level, enemies and HUD; the log is clean in all 18.
      Alcatraz has long thin brown poles running from the bottom of the
      screen toward the horizon, in front of the tank: the original draws
      them too (2026-12-18, seen on the Wii's TV; `campaign-alcatraz` run
      against the original, frame 1900: the same pole in the same place).
- [x] Controller Pak found (a fresh image is formatted; the notice is
      skipped): the runtime's CONT_CARD_ON, as for BattleTanx. Not yet
      checked: a save written and read back.
- [x] The tank choice screen ("Tank Bucks", M1A1) shows the tank as a
      translucent white shape: the original does too (`tank-choice` test,
      9.7 / 10.6).

## Found in the battle (2026-11-30)

- **Dropped arguments.** 18 functions called with no arguments where the
  original left them in $a0/$a1 (checked in the ROM's code with
  mips-linux-gnu-objdump: the registers untouched since the caller's
  entry). Several callers are themselves declared (void) and only pass
  their own arguments along (func_800C42A0, func_800C282C ...): on the Wii
  they take and forward them. Calls through casts where the callee's
  declaration says (void).
- **Stack overruns.** The AI's path code read through a null object
  (100,000s of reads at 0xF4/0x130; a crash on a Wii, where low addresses
  are not mapped). The object was valid on entry: a callee overwrote the
  caller's saved registers. Found with `make STACKCHECK=1` (GCC's stack
  protector on the game's code; `__stack_chk_fail` in bt2_stubs.c logs a
  back chain; the smashed function is the one that *ends* at the first
  address, since the failing call is its last instruction):
  - func_80081EA4 passed `&hit`, a 4-byte pointer, where func_800B49E0
    writes a 0x24-byte contact;
  - func_800890E8's `M2C_UNK sp10` (4 bytes) got an 8-byte vector;
  - func_800B95C8 wrote heights[] as `((float *)(corners + 4))[i]`,
    assuming the N64's frame layout;
  - func_800B3748 can write up to four contacts past 32 into the callers'
    32-entry buffers; it now stops at 32.
  With these the battle test's log is clean.
- [x] static_checks.py (2026-12-01, source checks only: no N64 ELF): four
      calls passed fewer arguments than the callee reads, and worked only
      because GCC left the registers alone: func_800EE288 → func_800EDF14
      (`out`, written through), func_8008616C → func_80085C30 (the mode),
      func_80097BC4 → func_8009ED00 (DMA destination and size),
      func_800FBB34 → func_800FD2A0 (the wave bank's ROM address, added to
      every sample). Each now passes what the original leaves in $a1-$a3.
      weapon `sel[1]` is indexed by byte offset. The rest are in
      checks-reviewed.txt.
- [x] The frame's two lists of commands have about four times the N64's
      room on the Wii (func_80079CB8, 2026-12-26): nothing checks them, the
      main one holds 5596 commands, and the second buffer is followed by the
      lists that start a frame. BattleTanx overflowed the same layout with
      four players (its NOTES.md, "Slow stretches"); not seen here.
- [x] Black pictures and only 20 new ones a second with the 60 fps setting,
      four players (on the Wii, 2026-12-26; Dolphin too). The game's
      scheduler shows the last frame buffer again when the next picture is
      not ready after two retraces (func_800A1858), and by then may have
      drawn one ahead. The runtime copied its cleared buffer for such a
      swap, and took it for a new picture when it judged the game's pace, so
      the in-between pictures were never stopped. Fixed in the runtime
      (`n64rt_gfx_is_repeat`); BattleTanx has the same scheduler.
      On the Wii with the fix (2026-12-28, `speed-4p+240p+60fps`): 30
      throughout, 52.8 pictures a second on the TV on average (45.4 before).

## A wrong constant, and the function check (2026-12-27; PORTING.md, step 3)

- The burning hand of the bear on the 3DO logo (`800D942C_trigger_particles_update.c`): each spark lights
  the points beside it with `life * 3.0f / 64.0f` in the decomp's C; the
  original divides by 4 (the constant at 800752E8), 16 times as much. The code
  matches, the constant beside it was not part of the decomp's proof. Set
  under `TARGET_WII`. `const_check.py` finds no other in the game.
- The comparison of functions covers the attract mode and the tank choice (197
  functions, none different): the battle tests run on the port only, so there
  is no original to take a dump from. It stops early in the attract mode's
  dumps (func_800A6588, a camera with no object yet). With made-up arguments
  1,507 functions got through.

## 8 and 16-bit results and arguments (2026-12-27)

A function that gives a `u8` or `s16` leaves the rest of the register as it
is: its compiler (a GCC) let the caller cut the result down, by the caller's own
declaration, and the function its own narrow parameters. GCC on the Wii relies
on the other side having done it, and where a file declares a function
otherwise than its definition nobody does. 45 such results and 598 arguments
in the source here; `narrow.mk` (`wii/tools/narrow_calls.py`) cuts each at the
call while the game is built. None is known to have shown.

## Tanks that did not look for a way around (2026-12-27)

`func_80081EA4` asks whether something stands between a computer's tank and
where it wants to go; if it is a thing of kinds 1 to 4 it has the path made
anew around it (`func_80081C78`). The kind is a variable of its own in the
decomp's C (`info.id`), set nowhere: in the original's frame it lies in the
0x24 bytes `func_800B49E0` writes through `&hit`, at 0x20. Here it was 0, so
no tank ever did so. `info` is that part of the buffer now. Found by
`uninit_check.sh`. The battle tests have no original to compare with; how the
computer's tanks drive is for the Wii to show.

## Gaps in the sound with four players (2026-12-30)

`speed-4p+240p+60fps` on the Wii: 4 to 10 gaps of 1 to 4 ms in each 4 seconds.
The game's rule for its buffers (`func_800FF8C4`) makes one longer buffer when
little is left and no other until the reserve has been back to normal; it never
got back. The Wii build makes a longer one every time it is short. The
introduction (`attract`, `AUDIO=1`) sounds as before: 0.87 alike, 0.86 with
the old rule.
