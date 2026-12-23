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
came of it: Letter Adventure's NOTES.md. Not tried yet: a level played to
its end, speech against the original's sound, saving, and those levels on
the real Wii.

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
