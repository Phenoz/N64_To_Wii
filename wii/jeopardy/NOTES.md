# Jeopardy!: porting notes

Decomp: github.com/TheGh0stShip/Jeopardy-N64, commit b6c1b19 (2026-11-22).
No LICENSE file; TheGh0stShip allowed the use of all their decomps on
2026-12-10. Public with the rest:
in `setup.sh` and the README since 2026-12-14. Version: USA, SHA-1
c5bcf3eff6bcdd9e7846ce5fd5db3095db9c58ed (the decomp's README gives the
same). It was never on the Wii's Virtual Console. The decomp is cloned to
`jeopardy-decomp/` (git-ignored). Wheel of Fortune (`wii/wof`, same
publisher, GameTek) is the same engine: see "Wheel of Fortune" below.

## Status (2026-12-13)

Plays in Dolphin: the options menu and its six submenus, Player 1's
avatar and name, a whole show with two computer opponents (the board and
its categories, the clues, the lockout, buzzing in, the answer keyboard
with its suggestion line, the pause, right and wrong responses and their
scores, a Daily Double and its wager, the computer players buzzing,
typing and picking, the end of a round, Double Jeopardy!, Final
Jeopardy!'s wager and response, the results and the champion), two and
three human players on their own controllers, a game where nobody reaches
Final Jeopardy! and a second show after it. Nine tests pass against the
original (`tests/README.md`), logs clean. Not tried: Configure New Game
and Quit after the show. The strict pass (round, final)
gives the same results as the normal one, the software renderer (boot)
1.0 / 5.2.

## Intake (PORTING.md, step 0)

| Question | Answer |
|---|---|
| Complete? | Yes: 805/805 functions (N64 Decomp Kit, `link/units.tsv`) and all of the program's data, relinked byte for byte. 758 are plain C, 2 C with inline assembly, 45 handwritten assembly: the entry point, libultra's (exceptions, caches) and KMC's debug monitor, which the runtime replaces, and one of the game's, the light-setting display-list emitter at 0x80018DEC (`jp_set_lights` in C). 33 C units come from other games of the same SDK, 26 of them Wheel of Fortune's under its names (`donors/main/src/wof`; `donors/main/proposed_symbol_addrs.txt` gives their Jeopardy! addresses) |
| Matches? | Yes, one unit per function: KMC GCC 2.7.2 -O0 for the game, IDO 5.3 for libultra (`manifests/`). No linked ELF, no symbol file: names are `D_<vram>` and `func_<vram>`, but for the 227 SDK functions in `symbols/sdk_symbols.txt` |
| Graphics microcode | Fast3D (libultra 2.0H, "RSP SW Version: 2.0H, 02-12-97"): text at 0x80037C00 (`jeopardy.ld`), data at `D_800714A0` |
| OS layer | libultra 2.0H with the SDK scheduler (`osCreateScheduler`, unit_8004B158.c) |
| Audio | The classic audio library: compressed-sequence player (`alCSPlayer`) and sound player (`alSndp*`). The runtime's synthesizer in its classic mode, the players from `toolchain/ultralib` |
| Overlays | None: one program, ROM 0x1000 to 0x80000400..0x80092A08 (code to 0x8004DDF8, data to 0x80076178, then 82 more game functions to 0x80092A04), BSS to 0x80156F68 |
| Saves | None: no EEPROM or Controller Pak function is linked (their names appear only in declarations in library units) |
| Region | USA |

## How it is built

The same-address image, as Elmo's Letter Adventure (`wii/elmola`) and
Rugrats: the ROM's program (ROM 0x1000 to 0x80000400) is copied to Wii RAM
at its N64 addresses from 0x80003400 up (below that the Wii keeps its
exception vectors) and the Wii program is linked at 0x80400000
(`N64_FIXED_RANGES`). Each N64 function address gets a branch to its Wii
function (`gen_syms.py`, `jeopardy_entry` in `jeopardy_stubs.c`). Below
0x80003400 is, after the entry point, the game's read-only data
(0x8000043C..0x80002638: strings, float constants, switch tables), then
three game functions: a copy of the data lives in the Wii program
(`jeopardy_lowimage`), `D_` names there point into it, and the 158 data
words that point into it (the two string tables at 0x80055DF8 and
0x800583A4: exactly the relocations of `src/data/data_80055B60.c` and
`data_800580D0.c`) are rewritten at boot. The three functions there are
only called by name, so they need no branch.

- `gen_units.py`: the units to compile, from `link/units.tsv`. The game's
  C (444 units, 25 of them Wheel of Fortune's, each built with
  `-D<wof name>=<jeopardy name>`) and, of the library range
  0x80036764..0x8004DDF8 (KMC's debug monitor, libgcc, libultra,
  libaudio), only the scheduler and `guRandom` (the game's random
  draws as the original's). The rest is the runtime's; the gu maths and the audio players are
  built from `toolchain/ultralib` (`GU_KEEP`, `AUDIO_KEEP` in the Makefile).
- `names.txt`: library functions whose units carry a WoF or wrong name
  (`alCSPSetSeq` and the other players, `osScGetCmdQ`, libgcc's 64-bit
  division) and the light-setting display-list emitter at 0x80018DEC,
  which is `jp_set_lights` (`jeopardy_stubs.c`): its unit is assembly.
- Floats passed as integer bits (`guPerspective`, `guLookAt`, `guScale`
  called with the MIPS argument words): the library sources are indexed
  too (`DEF_SRCS`), so `cast_calls.py` and `gen_float_wrappers.py` (2
  wrappers) see the true parameter types.
- No sound at first: the decomp's units for `alInit` and `alClose` were
  lifted with one parameter too few (the N64 code leaves the other in a
  register for `alSynNew`/`alSynDelete`), and `cast_calls.py` took them
  for the prototypes, so the game's call lost the synthesizer config. The
  runtime's mixer took garbage for its rate, its players ran once and
  never again. The two are left out of the index (`LIB_SHORT_DEFS`): the
  calls pass their arguments as they are. The music is one long ADPCM
  sound in the sound player (`alSndpPlay`), not a sequence.
- The title (the board flying in) was black: its lit vertices have alpha
  0 (the normal's fourth byte), drawn with alpha compare on (threshold,
  blend alpha 1) in `G_RM_AA_ZB_OPA_SURF`. With `ALPHA_CVG_SEL` (and not
  `CVG_X_ALPHA`) the RDP compares the pixel's coverage, not the
  combiner's alpha, so the N64 draws them; the runtime compared the alpha
  and dropped every pixel. Fixed in the runtime (`gfx_f3dex2.c`, the alpha
  test setup).
- `alGlobals`: the runtime's `alInit` does not record it; the players need
  it (`jp_alInit`, as BattleTanx and Wheel of Fortune).
- `N64RT_CONT_EVENT_ONLY`: the controller thread (`func_80008190`) reads the
  controllers with the one-slot queue it also gave the SI event, so the
  runtime's null completion message filled it and the thread read through
  a null pointer.
- decomp-wii.patch:
  - The main loop (`func_800360B4`) and the graphics wait
    (`func_80009258`) wait on counters other threads change in empty loops:
    GCC read them once and looped for ever (the first boot: "The game
    stopped responding", one graphics task finished). Read through
    `volatile`, with `plat_sleep_us(200)` inside so fast-forward sees the
    game idle; the main thread also sleeps between passes
    (`func_800363F8`), where the N64 spun.
  - `TRAP_UNLESS` in `func_8001F56C` is a MIPS `break`: left out.
  - Unsequenced copies and compares (14, in 12 units): `a[i] = b[i++];`,
    `if (a[j] != b[j++])`. The N64's compiler took the left side first,
    with the old index; GCC here does the right side, increment included,
    first. The answer keyboard's suggestion line ("WHO WAS ?", copied by
    `func_80026BEC`) came out empty, and a computer player's typed answer
    (`func_8001A330`) was lost, so it was always judged wrong. Rewritten as
    `a[i] = b[i]; i++;` under `TARGET_WII` (each checked against the ROM's
    code). Found with `-Wsequence-point` over the built units (the build
    has `-w`); none left.
- `osClockRate` (`D_80072338`) is scaled to the CPU counter's rate in
  `jeopardy_entry`, as libultra's `osInitialize` does and the runtime's does
  not: at 62.5 MHz every timer the game builds on `osGetTime` ran 4/3 long
  (the legal screen and the GameTek logo, `func_800192F8` in half-seconds;
  the clue's lockout and the answer time, in seconds).
- Test clock `tick_addr=80156EE4`, the retrace count's low word (60 a
  second). Not `guRandom`'s seed, stepped once per game step: the logos step
  as fast as the CPU allows (no retrace wait), so by steps the port ran 100
  frames behind.
- `game.conf` `addr=` lines: the variables the tests poke (no N64 ELF is
  built). The tests log the game's state variables themselves (`watch`
  lines; run-tests.sh looks state variables up in an N64 ELF).
- `checks-reviewed.txt`: the static checks' five findings, all in library
  units that are not built but one (`func_8001F0B4` passes a u64 as two
  words, which `cast_calls.py` lays out as o32 did).

## Against the original

- The reference emulator runs with `CountPerOp=1` (game.conf `ref_set`): at
  Mupen64Plus's default (2) its CPU was too slow for the game, which
  dropped retraces: steps of 5 or 6 retraces where it asks for 4, the
  title, the board's animations and the host's videos (one frame a step)
  ran behind the port's (the menu at 1001 against 931), and the retrace
  count fell behind the clock. Since, boot matches throughout (0.6 / 3.5);
  the original still takes a few longer steps while the board flies in,
  so it reaches the categories about 40 frames after the port; their
  reveal then takes 938 frames against the port's 900 (steps of one
  retrace on both sides; why is not known), and the first "Player 1
  selects" comes about 80 frames after the port's.
- Mupen64Plus times a retrace from the video clock (48.68 MHz) in CPU
  counter units (46.875 MHz): its seconds by `osGetTime` are 57.7
  retraces, an N64's and the port's 59.94. What the game times by the
  clock (the clue's 10-second lockout and 15 seconds to buzz, the answer
  time, the results) ends about 4% sooner in frames in the reference. This
  build of the core has no `CountPerScanline` to set it. Tests press after
  both sides are ready.
- Random numbers: `guRandom` (`func_8003FDF8`) is drawn once per game step,
  by the draws (the 12 categories and Final Jeopardy!'s set as the show
  starts, one category a step, walking past the ones the difficulty or a
  repeat rules out; the Daily Doubles; the computer players' buzzing,
  typing and picks) and every few steps by the computer players' task
  (`func_8001A330`, slot `D_800E1008+0x380` of the task list). That task and
  the cursor's blink (`func_80033124`, `+0x300`) were started in the logos,
  where the steps' count depends on the CPU's speed: where they are in
  their countdown (word 3) when a test seeds `guRandom` differed between
  runs of the port, and the categories after the second with it. The tests
  set both countdowns with the seed; the port then draws the original's 13
  categories and Final in every run. Each wait timed by the clock leaves the
  two sides a few steps apart, so the draws after it differ: the tests seed
  again where both wait for the pad, and the Double Jeopardy! test ends at
  the computer player's second pick.
- The categories' list and Final Jeopardy!: `D_800DE028` (13 words, the
  thirteenth, `D_800DE058`, ends up the Final's), their text in
  `D_800DEFD8`'s buffer (`D_800E5C88`).

## Wheel of Fortune

Same engine, built the same way (`wii/wof`, ported in parallel): what one
needed the other did too. The empty wait loops (`volatile` and a sleep),
`N64RT_CONT_EVENT_ONLY`, `alGlobals`, the Fast3D text address, the low
read-only data image. The task list's three-word result (WoF's
`func_8000A664`) is Jeopardy!'s `func_80035858`: here `sp_frame.py` already
puts its locals in the N64's frame, so the third word lands in the padding.
The two found here after that: the runtime's alpha test with
`ALPHA_CVG_SEL` (fixed in the runtime, so Wheel of Fortune has it too),
and library units lifted with too few parameters taken as prototypes
(Wheel of Fortune's `wof_lib.c` gives the true ones, so it should not
have this).

## A byte of a number under its own name (2026-12-27)

`D_800E6E52`, `56` and `5A` of `D_800E6E50`, `54` and `58`: a position in
three numbers whose low halves have names (`func_80017188`).

Each is a variable that begins in the middle of another. GCC takes them for
two, and read the part before the whole was written: the value of the frame
before. One name under `TARGET_WII` (`#define PART (((u8 *)&WHOLE)[3])`);
`static_checks.py`'s two-names finds them.

## 8 and 16-bit results and arguments (2026-12-27)

A function that gives a `u8` or `s16` leaves the rest of the register as it
is: its compiler (a GCC) let the caller cut the result down, by the caller's own
declaration, and the function its own narrow parameters. GCC on the Wii relies
on the other side having done it, and where a file declares a function
otherwise than its definition nobody does. 3 such results and 57 arguments
in the source here; `narrow.mk` (`wii/tools/narrow_calls.py`) cuts each at the
call while the game is built. None is known to have shown.

## Next

- The real Wii: a release build on the card (the menu, a show to Final
  Jeopardy!, the music and voices), then `hw-test.sh` for the tests, and a
  strict pass of the other tests (`N64RT_STRICT=1`).
- Done 2026-12-20: two and three human players (tests twoplayer,
  threeplayer), a game nobody finishes above $0 and Continue With Same
  Settings after it (nofinal). Configure New Game and Quit are not tested.
- Wheel of Fortune (`wii/wof`, same engine) has the same task list: its
  tests would need the same countdowns set with the seed.

## The function check (2026-12-27; PORTING.md, step 3)

117 functions run beside the original's in frames of the tests, one different
(the third word of a returned struct, which nothing sets or reads); 358 with
made-up arguments, 5 different, each looked at: values the game never has.
