# Diddy Kong Racing: porting notes

Decomp: github.com/DavidSM64/Diddy-Kong-Racing (CC0), commit a5eb080
(2026-10-01). Version: US 1.1 (`REGION=us VERSION=v80`), the user's ROM
"Diddy Kong Racing (USA) (En,Fr) (Rev 1)", SHA1 6d96743d…, which the decomp
verifies.

## Intake (PORTING.md, step 0)

| Question | Answer |
|---|---|
| Complete? | 100% C for us.v77 (1852 functions, 0 non-matching), except handwritten assembly (`src/hasm`). C versions exist (under `NON_MATCHING`) for `collision.s` and `math_util`; **none** for `gzip_asm.s` (the inflate steps), `obj_animate.s` and `obj_shade_fast.s`: these need writing in C for the Wii build, from the assembly |
| Matches? | Yes; the build checks the ROM's SHA1 |
| Graphics microcode | **F3DDKR**: Rare's modification of Fast3D (the F3D family, not F3DEX2). Different command numbers (`G_VTX` 4, `G_MTX` 1, immediate commands 0xB6-0xBF), its own vertex command (`gSPVertexDKR`: 10-byte vertices, an append flag), triangle lists read from memory (`G_TRIN` 5, `gSPPolygon`: 16-byte triangles with their texture coordinates), display lists by DMA (`G_DMADL` 7), matrices kept in numbered slots (`gSPMatrixDKR`, `G_MW_MVPMATRIX`) and billboarding (`G_MW_BILLBOARD`: vertices added to vertex 0 after the transform). See `include/f3ddkr.h`. RDP commands are the standard ones. Needs a second command decoder in the runtime feeding the existing drawing back end; Perfect Dark (F3DEX, also F3D family) would use most of it |
| OS layer | Plain libultra (`osCreateThread`, own scheduler) |
| Audio | libultra's `alSyn` synthesizer (`audiomgr.c`), like Snowboard Kids |
| Overlays | None: one code segment from 0x80000400, data and heap up to 0x80400000 (8 MB used if an Expansion Pak is found; we report 4 MB) |
| Saves | EEPROM (`osEeprom*`) and Controller Pak (`osPfs*`, time trial ghosts), as in Snowboard Kids |
| Region | US 1.1 |

Out of scope by the old rule: Rare's microcode. Taken on because F3DDKR is
documented in the decomp (`f3ddkr.h`), emulators' high-level graphics code
handles it, and an F3D-family decoder is needed for Perfect Dark anyway.

## Status

- [x] Decomp builds from the ROM (step 1): `build/dkr.us.v80.z64` has the
      ROM's SHA1. setup.sh does it (the PCRE2 headers for its asset tool are
      unpacked into toolchain/pcre2 when the system has none); not yet tried
      in a fresh copy of the repository
- [x] Wii build (step 2): builds and boots in Dolphin; the intro and the
      attract mode run, with sound. `make SHOTS=1`, test `attract`.
- [x] Graphics of the menus match the original (test `menus`): objects,
      characters and sprites were missing (depth, see below).
- [ ] The attract mode's scenes depend on loading time: each intro scene's
      level loads in the background thread while the previous one is drawn,
      so what a given frame shows differs from run to run and from the
      original. Not a good test of the picture; the menus and races are.
- [x] A race runs (test `race-ancient-lake`: Tracks mode, Ancient Lake,
      car). The track, karts, HUD and minimap look like the original. The
      race clock runs slower per drawn frame than in the original (the port
      draws more frames per second; the game moves things by elapsed
      retraces), so held inputs take another line and frames differ: the
      test checks that it runs cleanly, like Pilotwings' flights.
- [x] Track select: the best-time digits are sprites of 32-bit textures
      loaded with LoadBlock's dxt 0 (odd rows stored pre-swapped for TMEM);
      the runtime now undoes that swap for 32-bit textures too (two texels,
      8 bytes, rather than 4 bytes).
- [x] The sun and lens flare: the decomp's C `vec3f_rotate_py` swapped its
      two angles (patched to follow the assembly); the sun was below the
      horizon. Light directions and particle directions use it too.
- [x] Adventure: new file, initials, the opening flyover and Taj's
      introduction on the hub island match the original (`adventure`); it
      then diverges by timing (Taj's talk ends later per drawn frame).
- [x] Flags never recorded (2026-12-24): the game writes them with counts
      from 32 (`1 << (j + 31)`), which MIPS reads as 0 up and the PowerPC
      turns into 0. Taj's three challenge unlocks (he came and asked again at
      every visit, and his menu never offered them), the scenes a world key
      opens and each world's boss scenes. `wii/tools/shift_count.py` in the
      compile rule masks all counts; test `taj` logs the flag on both sides
      (1, then 3). The key and boss scenes go through the same fix, not
      played through.
- [x] Static checks: nothing left (one finding, fixed in the patch).
- [x] Rare's audio additions: the effects switch (alFxReverbSet) and the
      stereo/mono/headphones pan modes go to the runtime's synthesizer. Since
      2026-12-29 also Rare's volume rule (`env.c`: not squared, unlike
      libultra's; `N64RT_LINEAR_VOLUME`) and the game's own
      reverb; before, all of it was a quarter too quiet. That one
      reverb serves both effect buses (func_80065A80 changes nothing): the
      sound effects' bus has AL_FX_BIGROOM in the original.
- [x] First hardware run (2026-11-29): no file-select highlight, choppy race
      audio, slowdown at the balloon. The highlight: G_SETCIMG/G_SETZIMG
      addresses were not resolved through the segment table, so the colour
      and depth images both read 0 and every fill rectangle was taken for a
      depth clear (fixed in the runtime). Audio and the slowdown: an integer
      mixer and a per-frame texture memo (commit ce8b03b); not yet checked on
      the Wii (HARDWARE-TESTS.md).

## The Wii build

- `dkr_asm.c`: C written from the assembly with no C version: sine and
  cosine (table lookups), `mtxf_transform_dir` (the decomp's C indexes the
  matrix wrongly), `obj_animate`, `obj_shade_fast` and
  `calc_dynamic_lighting_for_object_2`, and the gzip inflate steps (a
  deflate decoder of its own: the assembly is the classic inflate.c).
- `asm_data.py`: the tables in those assembly files (sine, arctangent, gzip,
  collision constants), made into C at build time from the decomp's source.
- `dkr_stubs.c`: microcode address symbols, interrupt masking, RDP/RSP status
  registers, rumble, debug print, Rare's synthesizer additions.
- The runtime is compiled against ultralib's headers (`toolchain/ultralib`,
  fetched by setup.sh): the game's gbi.h has only Fast3D's command numbers.
- Test clock: `gSPTaskNum` (0x80123a68), which flips on every drawn frame.

## Decomp patch (`decomp-wii.patch`, all under TARGET_WII)

- `src/main.c`: the start-up clear of the heap ran 260 KB past the end of
  N64 RAM (its size counted from the start of the variables): on the Wii,
  over the program itself, which froze at start.
- `src/camera.c`: a copy check that reads the cartridge directly (invalid
  address on the Wii) is skipped.
- `src/waves.c`: `header->unk70[colourID]` reads past a one-element array
  on purpose; read by offset so GCC cannot assume index 0.
- `src/hasm/math_util.c`, `src/hasm/collision.c`: the decomp's
  non-matching C, which never built: a typo (`yDelta`), a missing include,
  a return type. Checked against the assembly: `vec3f_rotate_py` swapped
  its angles (the sun was missing); `atan2s` rounded its table index where
  the assembly truncates, and `arctan2_f` truncated where it rounds (both
  rewritten as the assembly computes them). Since 2026-12-27 every one of
  them gives the assembly's results to the last bit (below).
- `src/get_stack_pointer.c`: no MIPS assembly.
- `libultra/src/io/pfsinit.c`: `__osPfsGetStatus` comes from the runtime.

## F3DDKR in the runtime (`n64rt/gfx_f3dex2.c`)

Detected from the task's microcode (`rspF3DDKRXbusStart`/`FifoStart`).
Fast3D's commands plus: matrices into slots (0x01, the whole transform),
10-byte vertices (0x04, with append and billboarding), triangle lists in
memory with their own texture coordinates (0x05; bit 16 switches texturing,
coordinates unscaled: the game's G_TEXTURE says off, scale 0), counted
display lists (0x07), move words 0x02 (billboard) and 0x0A (matrix slot).

Depth: the runtime gets GX's depth range from the projection matrix (clip
z = a * w + b). F3DDKR's projection is the identity (each matrix is the
whole transform), so a and b come from the combined matrix; with the
projection's, every depth was the same and objects lost the depth test
to the level (characters, karts, trees missing). Billboarded sprites are
drawn with the sprite matrix, which has no perspective: they use the last
perspective matrix's depth range (their vertices are added to a
perspective anchor). Billboarding adds all four of the anchor's clip
coordinates (GLideN64 does the same).

## Interrupts off (2026-12-07)

`dkr_stubs.c`'s `__osDisableInt` returned 0 and `__osRestoreInt` did nothing.
The game's threads are platform threads switched on interrupts, so a
critical section the game guards that way (libaudio's event lists, the
scheduler's) could be entered by two threads at once; Goemon lost a
scheduler client that way and froze on the Wii. They now call `plat_lock`
and `plat_unlock`, as the runtime's `osSetIntMask` does. race-2p and rumble pass with the same scores (2026-12-07).

## Freeze in the music player (2026-12-24)

Entering Tricky's second race (map 46; `boss-tricky-2`) froze the port in
`__CSPVoiceHandler`. Levels with an ambient tune (a waterfall, a cave) post
17 messages an update to the jingle player (`music_jingle_volume_set`,
`music_jingle_pan_set` for 16 channels); its queue holds 50. Three updates
without a sound tick in between filled it, libaudio dropped what came next,
among it the event that keeps the player going, and the emptied queue made the
handler go round for ever. Now (`TARGET_WII`, `event.c` and `csplayer.c`) a
full queue gives up a volume or controller message that a later one replaces,
and a player whose queue is empty starts again. The hold-up itself was seen
in two of three runs (frames 5421 to 5424), not in the last one, where a timer
was there to say what caused it: not known.

## The C beside the assembly, checked (2026-12-27)

`wii/dkr/tests/check_asm_c.py <dump>` runs the game's handwritten assembly and
the port's C for it side by side, on random numbers and on the level in a
memory dump of the original (PORTING.md, step 3). It found:

- **Ground without a texture was not solid.** The collision code takes a batch
  of triangles with no texture for ordinary ground; the decomp's C skipped it.
  Horseshoe Gulch has 86 such triangles that a kart can reach, in six batches.
- The search for triangles near a kart compared each grid row with the whole
  segment's edge instead of the row's own, so it looked at too many.
- Matrices for the graphics chip were cut off where the assembly rounds, and
  the area of a triangle was multiplied in another order: last digits only.

After the fixes 400 collisions, 33 animations and the shading in Horseshoe
Gulch are the same on both sides, and so are all 610 functions that
`wii/tools/shadow/shadow_sweep.sh dkr` reached in the dumps of its tests, after
two more fixes. 1,632 functions with made-up arguments: 35 differed in some
calls, each looked at (copy protection the port leaves out, values the game
never has).

- **A shadow's texture could jump at one corner.** `func_8002F440` keeps the
  corners' texture positions in two arrays of six; a shadow cut by the ground's
  triangles has up to eight. The N64's compiler had unused stack behind both;
  here the seventh of one was the first of the other.
- **Five or six time trial ghosts on a Controller Pak** went past an array of
  four in `ghostmenu_generate`, over what the function has to give back: a
  likely crash on opening the menu. No test covers it (needs a Pak with ghosts).
