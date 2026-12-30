# Sesame Street: Elmo's Number Journey: porting notes

Decomp: github.com/TheGh0stShip/Sesame-Street-Elmos-Number-Journey-N64,
commit 2e24ee2 (2026-11-21). No LICENSE file; TheGh0stShip allowed the use
of all their decomps on 2026-12-10. Public with the
rest: in `setup.sh` and the README since 2026-12-14. Version: USA, SHA-1
7195ea96d9fe5de065af61f70d55c92c8ee905e6, 8 MiB. It was never on the Wii's
Virtual Console. The decomp is cloned to `elmonj-decomp/` (git-ignored).

## Status (2026-12-11)

Boots in Dolphin through the logos and the title, START through the level
menu into the first level (Sesame Street, Elmo, the Count, the balloons).
`tests/boot.txt` (Letter Adventure's presses) passes: log clean, median
difference 3.4; the highest, 18.8 at frame 1000, is a logo fade the port
runs a little ahead in, as in Letter Adventure. `boot`
and `walk` pass on the Wii too (2026-12-14).

2026-12-23: the other seven levels tried in Dolphin (tests/README.md): all
load, draw and play as the original; how, and the two runtime changes that
came of it: Letter Adventure's NOTES.md. Not tried yet: speech against the
original's sound, and those levels on the real Wii. A level played to its
end: 2026-12-25 (`level-end`). The game saves nothing.

## How it is built

Letter Adventure's port (`wii/elmola`, NOTES.md there) with Number
Journey's addresses: the same engine and the same decomp layout. Shared:
`../elmola/gen_syms.py` (it reads the game from the decomp's game.mk) and
`../elmola/static_gu.py`. Number Journey's own:
- `libultra-replaced.txt` and the stub addresses in `elmonj_stubs.c`:
  Letter Adventure's, each matched to Number Journey's unit by its source
  with the names masked, or by its machine code with the addresses masked
  (the hand-written GSM routines; two pairs of identical synthesizer
  routines by their order). The library is 0x1970 bytes higher than Letter
  Adventure's throughout.
- The game units below 0x8004DE70 see the SDK headers with `-DGAME_SDK
  -DGAME_NUMBER` (the decomp's `tools/cc.sh`).
- Image: the data start at 0x8006CD00, F3DEX's text at 0x8006CDD0
  (`elmonj.ld`), the data after the RSP code at 0x8006EE58, the BSS at
  0x8007BF20. Test clock `tick_addr=80106c7c` (`func_8000C188`).
- decomp-wii.patch: Letter Adventure's fixes in Number Journey's files (the
  music driver's dropped arguments, the sound thread's race, the cast
  assignments in `func_8001FDA0`).

Everything else Letter Adventure needed (floats as integer bits through
casts, structs passed by value, stack locals read through a neighbour's
address) is done by the shared tools in `wii/tools/` (`cast_calls.py`,
`sp_frame.py`). Two of the model-matrix calls here take a pointer to an
array (`f32 (*)[4]`), which `cast_calls.py` first missed: Elmo was not
drawn, only his shadow.

Reference runs: Mupen64Plus's ROM database gives Letter Adventure
`CountPerOp=1` but not Number Journey. At the default (2) the emulated CPU
is too slow for the game, which drops retraces, so its steps (the test
clock) fall behind real time. Whatever the game times with the clock comes
early by steps: the voice clip that ends the first level's opening talk
(`func_80013410`, `osSetTimer`, 9.17 s) ended at about step 2700 there and
at 2788 in the port, so Elmo walked in the original and only turned in the
port. `ref_set=Core[CountPerOp]=1` in game.conf; both tests match since.

## Sine and cosine (2026-12-27)

The game reaches libultra's `sinf` and `cosf` by the names `__sinf` and
`__cosf`; calls by the plain names went to the C library, whose results differ
in the last digits. The Makefile points both names at libultra's
(`--defsym=sinf=__sinf,cosf=__cosf`).

## A byte of a number under its own name (2026-12-27)

`D_8012F13B` of `D_8012F138` (`func_800394FC`) and `D_80071753` of
`D_80071750` (the fade: `func_8000ADBC`).

Each is a variable that begins in the middle of another. GCC takes them for
two, and read the part before the whole was written: the value of the frame
before. One name under `TARGET_WII` (`#define PART (((u8 *)&WHOLE)[3])`);
`static_checks.py`'s two-names finds them.

## 8 and 16-bit arguments (2026-12-27)

Six calls pass more than the 16 or 8 bits the function takes; `narrow.mk`
(`wii/tools/narrow_calls.py`) cuts them at the call, as the function itself
does on the N64.

## The function check (2026-12-27; PORTING.md, step 3)

111 functions run beside the original's in frames of the tests, none different;
399 with made-up arguments, 22 different, each looked at: values the game
never has.

## The music's speed (2026-12-29)

libmus's audio thread makes buffers of 552 samples, one and a half retraces,
and skips one when the audio interface is full (`osAiGetStatus`, bit 31). The
runtime never said so: 1.5 times too much was mixed, the music ran that much
too fast, a third of it was dropped and the rest was heard 0.37 s late. The
runtime answers as the N64 does now (`wii/n64rt/ai_fifo.h`). `notecompare.py`
on test `walk`: 0.95 of the original's notes (0.78 before), heard after 48 ms.
