# Hot Wheels Turbo Racing: porting notes

Decomp: github.com/orymizak/hwtr-decomp, commit e0a4740 (2026-12-15),
MIT licence. 100% C, byte-matching. Version: USA, SHA-1
94913a07e49005ffd43dfdfa16ff5862bdb93748, 12 MiB. Never on the Wii's
Virtual Console. The decomp is cloned to `hwtr-decomp/` (git-ignored) and
built once (`setup.sh`: `make toolchain`, `make split`, `make`; the MIPS
binutils from `source toolchain/env.sh`): the Wii build takes every name's
address from its ELF, `build/hotwheelsturbo.elf`.

## Status (2026-12-21)

Boots in Dolphin to the Controller Pak notice and matches the original
there (`boot`: 24/24, diff 1.0-2.4, log clean, 2026-12-19). The menus
match through the main menu to a race's loading screen (`menus`: 18/18,
log clean; tests/README.md), and a race runs with the original's timing
(`race`: 13/13, log clean; the cars drift apart after the start). Strict
mode passes `menus` and `race` the same.

2026-12-21: the Controller Pak, two players, the other modes and sound.
`save` signs in a name with the keyboard and saves the profile to the pak
(16/16, 2.2/12.1), `twoplayer` races split screen (13/13, 4.7/14.1),
`modes` cycles the mode line and starts the Hot Wheels Cup (15/15; the
race drifts from 3600 as in `race`). `AUDIO=1` on `race`: the sound's
level and tone match the original's; the windows' match is 0.76-0.80 in
the menus and 0.2-0.7 in the race, where the cars drift apart.

2026-12-22: `signin` starts with the pak `save` ended with (`pak from
save`): the game loads the profile "AB" at start-up, Sign In shows it,
a letter is added and the profile saved again (12/12, 3.3/12.1).
`practice` and `airtime` race the two Practice modes (12/12 each; the
original's stunt score in Airtime is ahead at the end, the race drift).
Strict mode passes all four. Taking the port's pak out of Dolphin's SD
image left the backup copy of the save with stale bytes: Dolphin, killed
at the end of a test, had not written its last SD write; the port's pak
is now rebuilt from the log (PORTING.md).

The name keyboard typed only the last letter ("AB" came out "B"): the
name's buffer is declared as one byte (`extern u8 gKeyboardText;`) and used
as a 20-byte string, and GCC took `strlen(&gKeyboardText)` to be 0, so
`Register_PressKey` wrote each letter at the start. The game code is built
with `-fno-builtin-strlen` (Makefile).

The race showed a runtime fault: one frame in the countdown took 190 ms,
the game's clock skipped what was over 100 ms (Race_Update), and the
port's race ran 0.2 s behind. The texture cache's eviction freed textures
one by one, each waiting for the GPU (`plat_gfx_tex_destroy`); it now
waits only when the GPU has had work since it was last seen idle. Found
with the profiler's main-loop samples (`N64RT_PROFILE`, now with
`N64RT_PROFILE_EVERY=<retraces>`; `RT_EXTRA` reaches the Wii-side files in
this Makefile).

The first builds printed nothing at all, not even the runtime's first line:
the game's own copies of standard C functions (src/libc, KMC's library)
replaced newlib's, which libogc calls before main. They are left out now
(Makefile, LIBC_DROP), except those whose results the game depends on:
rand, sin/cos, strlwr, and strcasecmp (upper-case comparison; the file table
is sorted for it, and newlib's lower-case one sorts '_' differently).

## Intake (PORTING.md, step 1)

- Compiler KMC GCC 2.7.2 (`-G0 -mips3 -mgp32 -mfp32`), libultra 2.0K
  headers (decompals/ultralib) with the game's own `include/`.
- NuSystem, compiled from the decomp (`src/nusys`): its scheduler, graphics
  and controller managers, the Controller Pak calls. The game's own sound
  driver (`src/snd_*.c`, `src/audio*.c`) on n_audio, with libmus's frame
  thread (`src/libmus`); audio tasks go through NuSystem's scheduler
  (`src/audio_task.c`).
- One graphics microcode in use: F3DEX2 (`Gfx_SendTask` always takes entry
  0 of `gGfxUcodeTable`; the table also holds L3DEX2, the Rej and NoN
  variants, F3DLX2_Rej and S2DEX2).
- Layout: entry ROM 0x1000 at 0x80060400, the program to 0x80101E70, BSS to
  0x8014ECD0; then the heaps: main heap to 0x8023E000 (Z buffer there),
  frame buffers at 0x802D4000 and 0x8036A000, a second heap 0x80263800 to
  0x803B5000. Below the program the sound buffers: the sound-effect bank at
  0x80000400, the wave bank's table at 0x80010400, the song at 0x80020400.
  With more than 4 MB (`osGetMemSize`) a heap at 0x80400000.
- Files: a table of the ROM's files (`gFileTable`, `rom_files_*`), some LZ
  compressed (`src/lz.c`).
- Saves: the Controller Pak (NuSystem's pak calls on libultra's pfs).

## How it is built

As the Elmo games (wii/elmola): the N64 image (ROM 0x1000 onwards: code,
microcode, data) is copied to its N64 addresses at start, the BSS and
heaps above it cleared to 4 MB, and the Wii program linked at 0x80400000.
`gen_syms.py` reads the decomp's symbol table: every N64 function address
gets a branch to its Wii function (function pointers in the image's data),
undefined names get their N64 addresses (data, ROM offsets of files,
segment numbers). The five variables the C defines itself
(`gFileTable` and four more) are placed at their N64 addresses by
`gen_layout.py`. `hwtr_stubs.c`: the entry (`hwtr_entry`, then the game's
`main`, built as `hwtr_main`), n_audio's calls on the runtime's mixer
(classic mode), and the OS calls the runtime has under other names or not
at all.

Built from the decomp: the game, NuSystem, libmus's thread, the game's own
C library, libultra's gu maths, alCopy and the pak file system (the
runtime's `contpak.c` below it). The runtime's: the OS, the audio heap, the
synthesizer.

## Changes to the decomp (decomp-wii.patch, under TARGET_WII)

- `src/particles.c`: `Quat_FromAxisAngle` declared as taking a pointer for
  its result, which is how MIPS returns a struct; the definition returns
  the `Quat`.
- `src/debris.c`: `TrackObj_Smash` declared with three floats, defined with
  a `Vec3f` by value (three registers on MIPS, a pointer on the PowerPC).
- `src/scene.c`: its `memcpy` declaration conflicts with the C library's.
- `src/input.c`: `Rumble_ProbeAll` used before its definition.
- `src/audio.c`: the sound-effect bank goes to a buffer of its own, not to
  0x80000400 (the Wii's exception vectors).
- `src/snd_driver.c`: the game's copy of `n_alSynNew` and its reverb set-up
  left out; the runtime's mixer is told the output rate.
- `src/libultra/io/pfschecker.c`: `osPfsIsPlug` is the runtime's.
- Arguments the N64 left in registers, passed explicitly (static_checks
  arg-count and dropped-arg, traced in the original's code with
  `wii/tools/argregs.py`): `File_LoadAlloc` and `File_LoadAllocCopy` pass
  the name to `File_GetSize` (it searched for a null name and crashed);
  `ModelData_Load` the model to `WorldData_Relocate`; `Gfx_SetLookAt` the
  camera to `Mtx_New`, and takes the matrix from `gMtxHead` (`Mtx_New` is
  void; its result was v0 left by `Mtx_FromF34`); both `Car_Respawn` calls
  the car; `RaceView_Draw` its `dt` to `Cars_CollideObstacles`;
  `Screen_ApplyLights` takes the count `Light_Reset` passes (6);
  `Snd_AllocGlobal` and `Snd_Alloc` the size (`Audio_Init`: 0x4000), and
  `Snd_Alloc` returns the block; `Snd_PlaySfxSimple` the sound;
  `AudDma_Callback` the length to `AudDma_Find`.
- Calls through function pointers with fewer arguments than the function
  takes (static_checks arg-count, pointer case): `src/menu_input.c`'s
  `Input_PressedOnce` and `Menu_IsKeyHeld` called `sysInputIsKeyHeld` with
  the controller only, so the key was whatever the register held and no
  menu answered A; `src/race.c`'s `RaceAudio_Load` passed a track sound's
  position to `SndSrc_SetPosition` as three words (a `Vec3f` by value on
  MIPS, a pointer on the PowerPC: the floats were read as an address).
- `src/lz.c`: `*out++ = *(out - (distance + 1))` is unsequenced; the
  original (-O0) moves `out` first and copies from `distance` bytes back.
  GCC read one byte further back: every compressed file came out wrong.
- `src/hud.c`: `Font_GetKerning(0, *s++, *s)` (nine calls), unsequenced:
  the original passes this character and the next.

Outside the decomp: `hwtr_stubs.c` has `bcopy`, `bcmp` and `sqrtf` (the
names had resolved to the N64 image's MIPS code: `nuContDataGet`'s
`bcopy`), and the build has libultra's video-mode table (`vitbl.c`,
`N64RT_VI_SIZE`): the game sets the 640 x 480 modes, which the runtime's
empty table drew at twice the size.

In the runtime: `osGetTime` counted from the Wii's real-time clock (years),
not from start-up as on the N64. The game keeps milliseconds in signed
32-bit numbers (`Time_GetMillis`); past 2^31 the first race frame's time
step was negative and `Explosion_Update` brought every free explosion slot
to life (null textures drawn every frame). It counts from start-up now
(`plat_time`, 2026-12-19).

The reference runs (game.conf `ref_set`, `ref_rom_set`) use mupen64plus's
interpreter with the Expansion Pak off and one count per instruction:
`DisableExtraMem` is only read from the ROM database and only the
interpreter honours it; the default two counts per instruction run the
N64's clock-timed events early in its frames (Hybrid Heaven's demo ran
ahead of the port with it).

2026-12-22, the race drift: the AI has its own generator (`gAiRandSeed`,
ai.c), seeded once in `Ai_Init` from `rand()`, and the load draws
`rand()` a different number of times on the two sides (it runs at its own
speed), so the other cars drove differently from the first bend. The race
tests now hold both seeds (`pokeif ... gRacePhase eq 0`) until GO;
holding them until `gRaceSimTime` turns nonzero did not work for the AI's:
the port goes from `Ai_Init` to the race's first step with no controller
read between. `race` now matches to frame 3000 (was 2400; worst frame
29.3, was 56.7).

2026-12-25, what is left of it: not a fault of the port. The physics runs in
fixed steps of 10 ms (race.c), but a car's crash, spin and self-righting
(car.c: `(*rnd)(24) - 12` on each axis) draw from the same `rand()` as the
particles, which draw per picture; the two sides draw a different number of
pictures, so the first bump that uses it (3200) goes differently. Up to there
the player's car is within one 60 Hz step of the original's path. With
`__rand_seed` held at one value through the whole race on both sides, 3200
matches (10.5, was 18.4) and the cars part at 3400. `race` keeps holding it
only until GO, as holding it changes the race itself.

## Objects that move the track (2026-12-26)

`TrackObj_Update` calls `Track_SetLinkTransform` through a pointer declared
with three floats; the function takes one structure of three. On the N64 those
are the same registers, on the Wii a structure goes by address. The patch
declares the pointer as the function is. No track object of the tracks tested
gets there; found by `wii/tools/static_checks.py` (struct-pointer).

## The function check (2026-12-27; PORTING.md, step 3)

194 functions run beside the original's in frames of the tests, none different
(`Cars_CollideObstacles` skipped, reason in `shadow.conf`); 1,550 with made-up
arguments, 30 different: one fault ("Every driver had the number 0", below),
values the game never has, and the last bit of its sine and cosine, whose
original library rounds towards zero.

## 8 and 16-bit results and arguments (2026-12-27)

A function that gives a `u8` or `s16` leaves the rest of the register as it
is: its compiler (a GCC) let the caller cut the result down, by the caller's own
declaration, and the function its own narrow parameters. GCC on the Wii relies
on the other side having done it, and where a file declares a function
otherwise than its definition nobody does. 41 such results and 81 arguments
in the source here; `narrow.mk` (`wii/tools/narrow_calls.py`) cuts each at the
call while the game is built. None is known to have shown.

## Every driver had the number 0 (2026-12-27)

`Save_NewId` draws the random number that tells one driver, and one Controller
Pak's save, from another. The decomp defines it `void` and its three callers
take what is left in the register; GCC put it in line and stored 0 in all
three. So the game could not tell two drivers apart when it looked for those
of last time (`playerIds`), nor which pak a driver came from (`saveId`). It
returns the number under `TARGET_WII`. The function check had shown it
(`SaveSlot_Add`, 33 of 60 made-up calls) and it was passed over at first.
Saves made before keep their 0.

## Next

1. The Wii (`wii/HARDWARE-TESTS.md`).
