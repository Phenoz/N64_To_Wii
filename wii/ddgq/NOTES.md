# Donald Duck: Goin' Quackers: porting notes

Decomp: github.com/TK22-26/donald-duck-goin-quackers-decomp, commit e19453cb
(2026-12-20), MIT license. Its README says an AI assistant helped with its
tools and documentation. All 3,107 functions and the data are C and match
(its microcode is assembly). Cloned to `ddgq-decomp/` (git-ignored). Version:
USA, 20 MB; copies filled up to 32 MB have another checksum (`setup.sh` takes
both). It was never on the Wii's Virtual Console.

## Status (2026-12-28)

Works in Dolphin and matches the original there: boot, notices, title, the six
recorded demos, menus, a new game with its save on the Controller Pak, the
story's opening, the hub, and the start of all 24 levels (tests/README.md; six
of the 16 tests also in the strict mode). No level has been played to its end.

On a Wii (2026-12-28, by the test batch, nobody at the controller): all 16
tests, the speed runs of the tours, 240p and 60 fps ran to their end. The
pictures score against the original as Dolphin's do, the saves are the same
byte for byte, the sound is as loud, no GPU lock-ups. Speed: 60 pictures a
second in every level once it is loaded, the demos at their recorded 20 to 30;
the processor needs at most 3.5 ms of a picture's 16.7 to draw it.

## How it is built

- The decomp's CPU build (`matching/build.py cpu`) needs no ROM; its ELF gives
  the Wii build every name's N64 address. The game's 540 variables sit at those
  addresses (`N64_FIXED_RANGES`), in 8 MB (an Expansion Pak); the Wii program
  starts above, at 0x80800000.
- One function per file, 3,057 files. `game.conf` has `sources=matching`, the
  folder in the decomp that holds `src/` and `include/`, for the check tools.
- The cartridge has three program segments. The game loads two of them itself,
  over memory it has just filled with 0xCC, one of them again before every
  level. So `ddgq_entry` puts the Wii build's initial data (whose function
  addresses are the Wii's) into the copy of the cartridge in memory, and the
  game's own loads bring it back.
- Replaced by the runtime: libultra but for the Controller Pak's file system,
  and libaudio's synthesizer (`GAME_DROP` in the Makefile). Assembly redone in
  C: the matrix products (`ddgq_stubs.c`).
- `-fno-delete-null-pointer-checks`: the link sets `gProgramCompressed` at
  address 0 for "no", and GCC takes a symbol's address for never 0. Without
  it the game "decompressed" its program and read far outside the ROM.

## What is particular about it

**Pictures painted by the processor.** The logos and notices at the start,
the title, the Controller Pak screens and the loading animation are written
straight into the frame buffer. No display list means nothing to draw on the
Wii: the game seemed to hang at boot, waiting at a notice nobody saw. The game
writes back the data cache after each piece, so `os_writeback_dcache_all` is
`ddgq_painted` here, which draws the buffer (`N64RT_CPU_FRAMES`,
`n64rt_show_memory_frame`). The graphics and audio code write back the cache
for other reasons (`DDGQ_NO_PAINT`).

**Force matrix.** Characters' scale exists only in the matrix sent with
`gSPForceMatrix` (F3DEX 1: four moves, 0x9E, 98, 9A, 9C); the plain model
matrix before it is for the lighting. The runtime skipped those and drew
Donald as giant triangles over the whole picture.

**Time.** The game has no frame limiter: it draws as fast as it can and
measures how long each step took (16 to 133 ms). The N64 made 20 to 30
pictures a second, the Wii makes 60. Two things needed help:
- A demo has its steps' times recorded, and replays them however fast the
  machine is: on the Wii three times too fast. `ddgq_wait_step` makes each
  step last its recorded time.
- A few effects go one notch per picture whatever the time: the waves
  (`gWavePhase`, `gGridTick`), the sky's drift (`gBackgroundScrollS`), the lens
  flare's and the mirror's pulse, the mirror's turning, and the time window of
  the stick-inversion code. Above 30 pictures a second they go on as at 30
  (`ddgq_clock_tick`; in demos every step counts, as recorded).

**Controllers** are read at every retrace (`N64RT_PADS_EVERY_RETRACE`): with 60
steps a second, every other step got the buttons of the one before.

**Reverb.** The game sets one of ten reverbs of its own (preset 2; music
tracks can name another). It starts the synthesizer with a chorus and a filter
in every section and then sets the real values, mostly without either. A
section made with a chorus reads its tap through the resampler for good and
never writes it back, so this sounds unlike the same numbers in a plain
reverb. The runtime does it that way (`game_fx`, `N64RT_GAME_FX`), in blocks
of 160 samples as the original: two sections have taps closer than that.

**An address left in a register.** `mirror_find_plane` uses two pointers it
never sets; on the N64 they were what `screen_info` left in $a3 and $t0. Here
they point to two vectors of its own.

**Variable arguments.** `format_string` read its extra arguments off the
stack, where only MIPS has them: every save's name came out as garbage, with a
read at address 0 in the log. It lays them out as the N64 does now. The save
a new game writes is byte for byte the original's.

## Going straight to a level

Poke the level's name into `gNextLevelName` (800e1b72; the word at 800e1b70
takes its first two letters) and 6 into `gGameMode` (800e1b50): the game
unloads the level and loads that one. `tests/tour-*.txt` do it for all of
them. The names are in the ROM at 0xD641DA.

## Known differences

- The picture position from the options menu does nothing: the Wii shows the
  whole picture.

## Checks

`checks-reviewed.txt` has the findings that are fine. 2026-12-28, all on the
whole program: GCC's prototype and implicit-declaration warnings (nothing, so
no `narrow.mk`), `static_checks.py`, `uninit_check.sh` (`mirror_find_plane`
above; `error_code` passes an unset text to a print; `decode_resource` stops
in the case that would leave its mask unset), `bitfield_check.py` (nothing),
`bounds_check.sh` (nothing), `ptrcall_check.py` (24, all leftovers: the
original has the called address in $a3, or its caller's arguments),
`shrunk_check.py` (8, all right: `particle_find_oldest` is "return -1" in the
original too, its first loop always runs to the end), `number_check.sh`
(1,432 sums in seven tests: nothing).

Against the original's machine code (`shadow_check.py`, on 39 memory dumps of
13 tests): 2,546 of 2,906 functions compared on the memory the game gives
them, none differs but the two changed on purpose (`shadow.conf`). That
includes the C written here for the original's assembly. Made-up calls of the
rest: 16 differ in some, the port's own system calls, the last digit of three
maths functions, and arguments the game never has. `const_check.py`: 8, all in
the source (the compiler folded them; one is the text "Culling.c" read as a
number). `alias_check.py`: nothing.
