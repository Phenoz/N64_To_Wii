# Wheel of Fortune: porting notes

Decomp: github.com/TheGh0stShip/Wheel-of-Fortune-N64, commit f5f71c2
(2026-11-21). No LICENSE file; TheGh0stShip allowed the use of all their
decomps on 2026-12-10. Public with the
rest: in `setup.sh` and the README since 2026-12-14. Version: USA, SHA-1
b51b28660699bf029f862f51c319a5962fe9de9b (the decomp's README gives the
same), 4 MiB. It was never on the Wii's Virtual Console. The decomp is
cloned to `wof-decomp/` (git-ignored). Jeopardy! (`wii/jeopardy`, same
publisher, GameTek) is built the same way and shares 26 units of game C.

## Status (2026-12-12)

Plays in Dolphin from the logos to the credits: the menus and their
options (players, skill, game length), rounds of play (spin, call a
letter, buy a vowel, solve), computer players, two human players on two
controllers, the bonus round against its clock, the credits, and the
attract demo when the title is left alone, three human players, Bankrupt,
Lose a Turn, Free Spin and the jackpot won, a lost bonus round. Nine tests
against the original
(`tests/README.md`), all passing with clean logs (shots, median and
largest difference):

| test | shots | median | max | where they differ |
|---|---|---|---|---|
| boot | 22 | 8.2 | 36.0 | the opening, 1200-1800 (the original's load) |
| round | 42 | 3.1 | 41.4 | the wheel turning; round 2's computer turns |
| bonus | 45 | 3.2 | 41.0 | from the credits on (9425) |
| attract | 42 | 25.0 | 57.2 | the title 26 frames ahead; the demos' spins; the second loop |
| options | 46 | 8.0 | 46.0 | the opening and the computer players' turns |
| players | 35 | 3.2 | 38.6 | the wheel on screen; round 2's opening cut |
| threeplayer | 44 | 3.3 | 24.6 | the opening; the wheel's close-ups (1-2 degrees apart) |
| bonuslose | 19 | 3.1 | 25.9 | the title (from 10100) |
| threebonus | 44 | 3.8 | 41.0 | from the credits on (21770) |
| jackpot | 83 | 3.6 | 42.0 | the wheel's close-ups; 17800: the jackpot win's cut, at different moments |

The three new ones (2026-12-20) pass with `N64RT_STRICT=1` too, with the
same scores.

Where they differ (`tests/README.md`, Known differences): the original
loads the show behind a black screen for about 210 frames, so the port is
ahead through each opening; the wheel's clicks draw random numbers once per
game step, and the port steps 60 times a second where the original steps
30, so the scripts set the seed before each puzzle and each spin (chosen
so that both wheels stop on the same wedge, `peek 800beda8`); the
computer players' later spins drift apart. Timers in seconds run about
10% long in the original's emulator, and waits counted in steps run long
in the original when it slows down during them (the bonus win's).

- Seconds: the game times its idle pause (30 seconds without input), the
  attract demo (30 seconds) and the bonus round (20) with osGetTime
  divided by libultra's osClockRate, `D_80084218`. osInitialize sets it
  to the CPU counter's rate; the runtime's leaves the image's 62.5 MHz, so
  those timers ran 4/3 long. `wof_entry` scales it by 3/4 (as Rugrats
  does; the Jeopardy! port found it).
- The game runs at 60 steps a second in the port throughout. The original
  drops to 30 in play (two retraces a step); motion is scaled by the step's
  retraces on both sides, so it moves at the same speed, more smoothly.
  One exception: the confetti when a puzzle is solved spawns per step for
  50 steps, so it lasts half as long in the port (`func_800345E8`).

The 3D needs the runtime's alpha-compare fix in `gfx_f3dex2.c`
(`ALPHA_CVG_SEL`: the RDP compares coverage, not the combiner's alpha),
made by the Jeopardy! port for the same engine (commit fc0e2aa): without it
every lit model (vertex alpha 0, threshold 1) is dropped and the title and
the show are black but for their 2D parts.

Strict pass (`N64RT_STRICT=1`) of boot, round and bonus, and the software
renderer's (`N64RT_GPU=sw`) of boot and round: the same results as the
normal runs, logs clean.
static_checks.py: 0 to look at (5 reviewed, `checks-reviewed.txt`).
Never run on a Wii.

## Intake (PORTING.md, step 0)

| Question | Answer |
|---|---|
| Complete? | Yes: 775/775 functions, the cartridge relinks byte for byte. 750 are C: 442 the game's own (`exact`), 297 library C taken from other decomps (`donor`: BattleTanx, the SDK, Madden 64, Rugrats, Nagano), the rest libgcc and handwritten. 25 are assembly: the entry point, libultra's (exceptions, caches, interrupts) and KMC's 64-bit division; the runtime has all of them |
| Matches? | Yes, one unit per function (N64 Decomp Kit, KMC GCC 2.7.2 -O0). No linked ELF, no symbol file: every name is `D_<vram>` or `func_<vram>`, but for eleven in `config/reviewed_symbols.txt` |
| Graphics microcode | Fast3D (libultra 2.0H, "RSP SW Version: 2.0H"): text at 0x80034A88, data at 0x80082BC8 (`wof.ld`) |
| OS layer | libultra 2.0H with the SDK scheduler (`osCreateScheduler`) |
| Audio | The classic audio library (`alInit`, `alCSPNew`, `alSndpNew`): the runtime's synthesizer in its classic mode, the players built from the decomp |
| Overlays | None: one program, ROM 0x1000 to 0x80000400..0x800A5078 (code to 0x8004B718, data to 0x800887D8, more game code after it), BSS to 0x800FB898 |
| Saves | None found: the Controller Pak is only probed for a Rumble Pak (`func_8000420C`: `osPfsInit`, then `osMotorInit`) |
| Region | USA |

## How it is built

The same-address image, as Elmo's Letter Adventure (`wii/elmola`): the
ROM's program (ROM 0x1000 to 0x80000400) is copied to Wii RAM at its N64
addresses from 0x80003400 up (below that the Wii keeps its exception
vectors) and the Wii program is linked at 0x80400000. Each N64 function
address gets a branch to its Wii function (`gen_syms.py`, `wof_entry` in
`wof_stubs.c`); pointers in the data to the 15 functions below 0x80003400
are rewritten instead. The image below 0x80003400 is, after the entry
point, the game's read-only data (strings, float constants, switch tables):
a copy of it lives in the Wii program (`wof_lowimage`), `D_` names there
point into it, and data pointers into it are rewritten.

- `units.py`: the units to compile. The decomp has one file per function;
  a donor file holds the whole library source it came from, so a source
  with several functions appears once per function (all copies the same):
  one copy of each is built. Kept: the sequence and sound players, the gu
  maths and the scheduler; the rest of libultra is the runtime's. The
  library sources compile against `toolchain/ultralib`'s headers.
- `wof_lib.c`: the 63 library functions the game's C calls by address,
  under those names with libultra's own types. The decomp declares each
  callee per file as the MIPS code passed its arguments: guRotateRPYF,
  guScaleF, guTranslateF and guPerspective with integers for floats (o32
  passes a float after an integer in an integer register). With true
  definitions present, `gen_float_wrappers.py` (33 wrappers) and
  `cast_calls.py` convert those calls. Names: `wii/tools/libultra_names.py`
  against other games' code, each unit's donor file (MATCHED.tsv 'how'),
  and the calls.
- `alGlobals`: the runtime's `alInit` does not record it; the players need
  it (`wof_set_al_globals`, as BattleTanx).
- decomp-wii.patch:
  - The game thread waits for retraces in empty loops on counters other
    threads change (`func_8000648C`, `func_80005700`, and three `do {}
    while` copies): GCC read them once and looped for ever (the first boot
    hung there). Read through `volatile`, with `plat_sleep_us(200)` inside
    so fast-forward sees the game idle; the game thread also sleeps between
    passes (`func_800067D8`), where the N64 spun.
  - The task list's result (`func_8000A664`): tasks return three words
    (`struct n64dk_r12`, through a hidden pointer on both sides), copied
    into an 8-byte local; given its third word.
  - The ROM table read straight off the cartridge bus (`func_80006BFC`
    reads `D_B025D810`, ROM 0x25D810 through KSEG1, not by DMA): read from
    the ROM the runtime loaded (`plat_rom`).
- The clock for tests (`tick_addr`, game.conf): the low word of the 64-bit
  retrace count at `D_800FB810` (counted per retrace message in
  `func_800065D4`); its high word stays 0, so the hang watchdog saw no
  progress when given the whole number's address.
- `N64RT_CONT_EVENT_ONLY`: the controller thread reads the controllers with
  the queue it gave the SI event (`func_8000420C`).

## A byte of a number under its own name (2026-12-27)

`D_800B998A` of `D_800B9988` (`func_80031A54`).

Each is a variable that begins in the middle of another. GCC takes them for
two, and read the part before the whole was written: the value of the frame
before. One name under `TARGET_WII` (`#define PART (((u8 *)&WHOLE)[3])`);
`static_checks.py`'s two-names finds them.

`func_80089490` reads the time as two locals, seconds and the fraction, and
gives the address of the first to the function that fills both. GCC does not
put them side by side: the fraction was always 0. An array under `TARGET_WII`
(`static_checks.py`, side-by-side).

## Next

1. The real Wii (`hw-test.sh net wof round`, `wii/HARDWARE-TESTS.md`): the
   wheel and the stage at 60 steps a second, sound and voices, the clocks.
2. Done 2026-12-20: sound against the original's (`AUDIO=1`,
   `tests/README.md`, "Sound"): the same sounds, loudness and tone.
3. Done 2026-12-20: three human players, Bankrupt, Lose a Turn, Free Spin,
   the jackpot won, a lost bonus round (tests threeplayer, jackpot,
   bonuslose). Done 2026-12-26: a whole game to its bonus round (test
   threebonus: three puzzles, the bonus round won by player 3).
4. Done 2026-12-14: README status row, `setup.sh`, out of
   `HELD_UNLISTED` in `wii/tools/export-public.py`.

## The function check (2026-12-27; PORTING.md, step 3)

253 functions run with made-up arguments beside the original's, 6 different,
each looked at: values the game never has.

In real frames 92 functions run. 17 of them differ in the third word of a
returned struct that neither sets nor anyone reads, and one was a fault:

- `func_8000C50C`, the 24 wedges of the wheel as it comes apart in the titles,
  before the street scene: a matrix declared as 12 numbers with `x`, `y` and `z` behind it,
  which are its last row on the N64. GCC does not put them there: the wedges
  stayed at 0, 0, 0. One array of 16 under `TARGET_WII`.
- `func_8000ADEC` (found with `wii/tools/uninit_check.sh`, not by the frames):
  ends every other task and passes on a variable nothing sets, which says
  whether their objects are freed too. On the N64 it is the frame pointer the
  call before saved in that place, so always yes; it was 0 on the Wii. 1 under
  `TARGET_WII`.
