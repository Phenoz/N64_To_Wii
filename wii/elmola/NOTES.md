# Sesame Street: Elmo's Letter Adventure: porting notes

Decomp: github.com/TheGh0stShip/Sesame-Street-Elmos-Letter-Adventure-N64,
commit f61947f (2026-11-21). No LICENSE file; TheGh0stShip allowed the use
of all their decomps on 2026-12-10. Public with the
rest: in `setup.sh` and the README since 2026-12-14. Version: USA, SHA-1
97777ca06f4e8aff8f1e95033cc8d3833be40f76, 8 MiB. It was never on the Wii's
Virtual Console. The decomp is cloned to `elmola-decomp/` (git-ignored).
Elmo's Number Journey (`elmonj-decomp/`) shares the engine: the same build
should take it with `cc.sh`'s `END=8004DE70` and `-DGAME_NUMBER`.

## Status (2026-12-11)

Boots in Dolphin through the logos and the title, START through the level
menu into the first level (Sesame Street, Elmo, Big Bird, the balloons).
`tests/boot.txt` passes: log clean, median difference 3.5, every frame of
the menu and the level under 7. The highest, 18.8 at frame 1000, is a logo
fade the port runs a little ahead in. `boot` and `walk` pass on the Wii
too (2026-12-14).

2026-12-23: the other seven levels tried in Dolphin (tests/README.md): all
load, draw and play as the original. With the street (level 2) those are all
the levels the loader knows. Not tried yet: speech against the original's
sound, and those levels on the real Wii. A level played to its end:
2026-12-25 (`level-end`). The game saves nothing.

Going straight to a level: the menu sets the level number (`D_8012EFD0`)
to 2 about six steps before `func_80018A60` loads it, so
`pokeif 1950 8012EFD0 eq 2 8012EFD0 <level in hex>` swaps in another
(Number Journey: `D_8012F154`, first level 1, `func_80019470`).

Two runtime changes came of it (both games; build options so far, the
other games are as they were):
- `N64RT_PADS_EVERY_RETRACE` (plat_wii.c): the controllers are sampled at
  every retrace. The runtime did so at every second one, which Harvest Moon
  64 needs; a game with 60 steps a second got each change up to a step
  late.
- `N64RT_EDGE_BLEND` (gfx_f3dex2.c): cut-out textures (`CVG_X_ALPHA`) are
  mixed with what is behind them by their alpha, as the N64's coverage does.
  These games use an alpha threshold of 1 there, so every filtered edge
  texel was drawn solid, and the hedges had a blue outline against the sky.
  Found by drawing the original with `REF_GFX=angrylion`; the usual
  reference (Glide64) draws those textures blocky, which the N64 does not.
- The undersea levels (`undersea`, `reef`) are the only ones drawn in
  two-cycle mode, with texture LOD on and one level: TEXEL1 is then the
  same texture, not the next tile (`gfx_f3dex2.c`, "one texture level").
  Until 2026-12-25 the runtime dropped the second texture wherever there
  was fog, which hid it; from then to 2026-12-27 the seaweed was streaks,
  the bubbles were metal rings and the ground had a wrong grain.

## How it is built

The same-address image, as Rugrats: the ROM's program (ROM 0x1000 to
0x80000400) is copied to Wii RAM at its N64 addresses (0x80003400 up;
below that a trampoline would not fit) and the Wii program is linked at
0x80400000 (`gen_layout.py`, `N64_FIXED_RANGES`). `gen_syms.py` gives every
N64 function address a branch to its Wii function and lists the functions
below 0x80003400, whose addresses in data are rewritten at boot
(`elmola_stubs.c`, `elmola_entry`). libgcc's helpers (`__udivdi3` and the
rest) are the Wii's own: an N64 address for one ran MIPS code.

Units take their include paths from the decomp's `tools/cc.sh`: libraries
and game units below 0x8004C500 get the SDK headers and `-DGAME_SDK`.
Library units filed under `src/game` (the scheduler, sprites, the music
driver's random number, `osAiGetLength`) are named in
`libultra-replaced.txt` by address: `rt` for the runtime's function,
`keep` to compile the unit, anything else to drop it (n_audio's
synthesizer: the runtime's mixer in its classic mode, with `n_alInit` and
`n_alAudioFrame` wrapped). The GSM speech decoder and the speech mixer are
the runtime's `gsm_decode.h` and `speech_mix.h`, shared with Rugrats.
Graphics microcode: F3DEX (`elmola.ld`). Test clock
`tick_addr=80106880` (game.conf).

## What it took

- Floats passed as integer bits. The decomp calls functions through casts
  that match the MIPS code: `((s32 (*)(s32, s32, s32, f32))guPerspectiveF)
  (m, n, 0x42200000, ...)` passes 40.0f in an integer register, where o32
  puts a float that follows an integer. The PowerPC passes floats in float
  registers, so the projection matrix came out all zeros (a grey level, all
  triangles culled). `wii/tools/cast_calls.py` rewrites each such call to
  the definition's own types, converting the bits; for calls through
  `(T (*)())` or a declaration with no parameters it lays the arguments
  out as o32's argument words. Declarations that disagree with the
  definition: `wii/bt2/gen_float_wrappers.py` (one here).
- A struct passed by value for three words: `func_8001F1C8` (a model
  matrix) takes its scale as three integers, and callers pass a `Vec3` by
  value, which o32 splits into words and the PowerPC passes as a pointer.
  Every character was drawn flat (its matrix's first rows zero), only its
  shadow showing. `cast_calls.py` lays such arguments out word by word too.
- Stack locals read through a neighbour's address: `func(&sp38)` for a
  vector declared as three separate floats `sp38`, `sp3C`, `sp40`. The
  camera took its pitch from the wrong local, and the level's camera
  zones got wrong corners. `wii/tools/sp_frame.py` puts the `spXX` locals of
  each function that takes such an address (31 of them) into one buffer,
  each at offset 0xXX.
- Arguments left in registers: the music driver calls functions with no
  arguments where the N64 still had them in a0/a1 (`MusPtrBankInitialize`,
  `MusStartSong`, `MusStartSongFromMarker`, `func_8004EF48`): passed
  explicitly (decomp-wii.patch, `include/libmus/player.h` too). Without
  that, invalid reads in the sequence player and no music.
- The controller read: the game's SI queue is the main thread's, and the
  runtime's `osContStartReadData` sent a null message there besides the SI
  event (`N64RT_CONT_EVENT_ONLY`).
- Menu labels grey and dim: I4 tiles drawn with TLUT mode on, which the
  RDP reads as palette indices whatever the tile's format
  (`N64RT_TLUT_ANY_FORMAT`; standard in the runtime since 2026-12-25).
- The sound thread can find the command list cleared while it waits for a
  ROM read (`func_80012FA0`, decomp-wii.patch); `ChangeCustomEffect` reads
  an effect table the runtime's synthesizer does not have (stubbed).
- `unpin.py` copies of the gu functions that units define `static`:
  renamed so they do not clash with the SDK's (`static_gu.py`).
- Casts as assignment targets (`func_8001F490`, a GCC 2 extension):
  rewritten (decomp-wii.patch).

## Sine and cosine (2026-12-27)

The game reaches libultra's `sinf` and `cosf` by the names `__sinf` and
`__cosf`; calls by the plain names went to the C library, whose results differ
in the last digits. The Makefile points both names at libultra's
(`--defsym=sinf=__sinf,cosf=__cosf`).

## A byte of a number under its own name (2026-12-27)

`D_8012EFAB` of `D_8012EFA8` (how fast a level goes: `func_80038AAC`,
`func_800392D0`, `func_80039B0C`, `func_8003A34C`) and `D_800706D3` of
`D_800706D0` (the fade: `func_8000A7F0`).

Each is a variable that begins in the middle of another. GCC takes them for
two, and read the part before the whole was written: the value of the frame
before. One name under `TARGET_WII` (`#define PART (((u8 *)&WHOLE)[3])`);
`static_checks.py`'s two-names finds them.

## 8 and 16-bit arguments (2026-12-27)

Six calls pass more than the 16 or 8 bits the function takes; `narrow.mk`
(`wii/tools/narrow_calls.py`) cuts them at the call, as the function itself
does on the N64.

## The function check (2026-12-27; PORTING.md, step 3)

117 functions run beside the original's in frames of the tests, none different;
401 with made-up arguments, 23 different, each looked at: values the game
never has.

## The music's speed (2026-12-29)

libmus's audio thread makes buffers of 552 samples, one and a half retraces,
and skips one when the audio interface is full (`osAiGetStatus`, bit 31). The
runtime never said so: 1.5 times too much was mixed, the music ran that much
too fast, a third of it was dropped and the rest was heard 0.37 s late. The
runtime answers as the N64 does now (`wii/n64rt/ai_fifo.h`). `notecompare.py`
on test `walk`: 0.94 of the original's notes (0.78 before), heard after 48 ms.
