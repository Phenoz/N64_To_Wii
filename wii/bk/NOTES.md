# Banjo-Kazooie (`bk`)

Native Wii build of the Banjo-Kazooie decompilation
(gitlab.com/banjo.decomp/banjo-kazooie, CC0), US 1.0 ROM
(SHA-1 1fe1632098865f639e22c11b9a81ee8f29c75d7a). Started 2026-11-30.

## Intake (PORTING.md step 0)

| Question | Answer |
|---|---|
| Complete? | 100% C; three small assembly files (bkmemops64.s, bkgetsr.s, code_1E820.s) have C versions in `bk_asm.c` |
| Matches? | Yes: the decomp's build verifies the ROM |
| Microcode | F3DEX 1.x (`gSPF3DEX_fifo`), L3DEX for lines |
| OS layer | libultra |
| Audio | Rare's variant of n_audio (core1/n_audio) with a few of libultra's sequence player pieces; runs on the runtime's synthesizer (classic mode) |
| Overlays | Yes: core1 and core2 always loaded (0x8023DA20-0x803863F0), 15 level overlays sharing 0x803863F0 up. All are linked at once on the Wii; their shared names are `static` |
| Saves | EEPROM |
| Compression | core1, core2 and the overlays are rarezip-compressed in the cartridge; the assets and everything before 0xF19250 are where the decomp's ELF says |

## The Wii build

- The decomp built with `ANTI_TAMPER=0 ANTI_PIRACY=0` (its own switches):
  the checks checksum MIPS code the Wii build does not have.
- Entry (`bk_stubs.c`): the boot code's job (reading and decompressing
  core1, recording checksums, the table of compressed overlays) is skipped;
  `bk_entry` calls `core1_main`.
- `overlay_load` (patch): nothing is copied or decompressed (that would
  write MIPS code over the variables at core2's addresses). It calls
  `bk_overlay_loaded`, which gives the overlay's variables their initial
  values again and clears its bss, as a fresh load from the cartridge does
  on the N64: `ovl_sections.py` gathers each overlay's variables into
  `bkov_<overlay>_data`/`_bss` after compiling, and `bk_stubs.c` keeps a
  copy of the data from start-up (40 KB for all 14).
- Test clock (`game.conf`): `gGlobalTimer`, one per pass of the main loop.
- `ido_fixes.py`, in the compile pipeline: IDO initialises a local array from
  another (`u8 a[3] = D_80368830;`); GCC does not.
- Audio: Rare's n_audio keeps its players in the synthesizer's state
  (`n_syn->n_sndp`, `n_seqp1`...); `bk_stubs.c` keeps those fields as the
  game's n_alSynNew and add-player functions do, over the runtime's mixer.
  Its volumes are not squared as libultra's are (`n_env.c`:
  `N64RT_LINEAR_VOLUME`) and its reverb is its own (`sEffectsChain`,
  184 samples a block); without these two, until 2026-12-29,
  it played at 0.6 of the original's level.

## Decomp patch (`decomp-wii.patch`)

- Anti-piracy checks the switches do not cover: `anctrl_setDuration`
  (physical 0x238 must hold 0x10000003, or every animation is longer),
  `gWorldExitPad_update` (0x22C must hold 0x12600004, or exit pads never
  work), `ucode_load` (reads the RSP's memories).
- Functions that fall off their end where the caller uses the result: the
  original returned what the last call left in v0. `func_8032FB80` (the
  marker allocator: the player's marker was NULL), `viewport_getDistance`,
  `actor_spawnWithYaw_f32`, the draw functions ending in `actor_draw`, and
  others (GCC's -Wreturn-type lists 24; the rest have no caller that
  reads the value).
- Stack overruns (found with `make STACKCHECK=1`): `func_80340BE4` writes a
  fourth row of a 3-row array; `func_802C8484` passes one float where
  three are written. Both wiped the caller's saved registers.
- Three forward declarations made `static` to match their definitions.
- Calls into level overlays by address (PORTING.md, overlay-call): of the
  121 functions in overlays that core1/core2 refer to, 14 sit at an address
  where other overlays have functions too. All but one are reached through
  per-level switches (spawnqueue.c, code_9B990.c) or level-specific actors
  (egg collisions), so the decomp's names are right. The exception is
  core2's `D_803725F4` (code_C9F00.c): entries 5-12 are Clanker's Cavern's,
  but the decomp named two by the functions at the same addresses in Gobi's
  Valley and Click Clock Wood (`GV_func_80387960`, `chZubbaDocile_update`);
  the attract demo crashed entering Clanker's Cavern.

## Status

- [x] Boots (2026-11-30): the N64 and Rareware logos, the intro in Spiral
      Mountain (Banjo, Kazooie, Tooty, Mumbo), the title screen.
- [x] The attract mode: the title over Mumbo's Mountain, then demos in
      Clanker's Cavern and Bubblegloop Swamp, with a clean log.
- [x] Overlays' data is reset when a level is loaded (as on the N64).
- [x] A new game (`newgame`): the game select, the opening cutscene
      (Gruntilda and her cauldron), Spiral Mountain with Tooty and Bottles;
      log clean. The same scenes as the original, drifting apart in time
      (as in `attract`): the port's timing per main loop differs (to look at,
      as for Pilotwings 64: the game times animation by elapsed retraces).
- [x] setup.sh entry (needs Rust's cargo for the decomp's ROM tools).
- [x] The characters (2026-12-01): every animated model was invisible
      (shadows drawn), and a clean build crashed in model drawing:
      `animMtxList_setBoned` gave a 3-float local to `func_80345274`, which
      writes a 3x3 matrix, over the saved registers. Found by logging
      r14-r31 around each call. Stack-check builds now go to
      `build-stackcheck`, so their objects no longer mix with normal ones.
- [x] Cutscene camera values (2026-12-04): cutscenes/code_0.c passes floats
      to anSeq_func_80288E68/EB0/EF8/F38, whose definitions take the bits
      as s32, and an integer to func_80361C24, which takes f32 (MIPS passed
      all of them in integer registers). Under TARGET_WII code_0.c passes
      the bits, and func_80361C24 takes s32. Found by static_checks.py's
      param-type check.
- [ ] Static checks, playing (Spiral Mountain's moves), saving (EEPROM),
      the levels, hardware.

## Bit-fields without a sign, and the function check (2026-12-27)

`wii/tools/bitfield_check.py`: IDO takes a `u32 x : 8` as unsigned in a sum,
GCC as a signed number, which differs once the sum goes below zero. Two places
here: the snowman's button (`src/FP/ch/snowmanbutton.c`) and the ice cube
(`src/core2/ch/icecube.c`), written out under `TARGET_WII`. With the values
the game has, neither shows.

`wii/tools/shadow/shadow_sweep.sh`: 1,726 functions run beside the original's
in frames of the tests, none different (one skipped, with its reason in
`shadow.conf`); 6,401 with made-up arguments, 56 different, each looked at:
values the game never has.

## Calls with arguments left out (2026-12-27)

Seven calls of functions their file never declares lacked arguments the
function takes: the particles' and dialogue's drawing (`commonParticle.c`),
the drone's emitter, the bonus puzzle's cursor, the exit's direction, two
level functions in `code_956B0.c` and the zoom camera (`dynamicCam11.c`). On
the N64 the value is still in its register; in the Wii's normal build it was
too, by luck, so nothing showed. The build of `number_check.sh`, which calls
its checks in between, drew sprites through address 0. The patch passes them;
`static_checks.py` finds such calls now (arg-count).

## The bee swarm's stack (2026-12-26)

`chBeeSwarm_802CF434` gave `chBeeSwarm_802CF1C8` the address of one float for
a vector of three (`wii/tools/bounds_check.sh`): each bee's step overwrote two
words of the caller's frame. An array of three under `TARGET_WII`.

## The counters' pictures (2026-12-25)

The blue egg, gold feather and Mumbo token beside their counters were all but
invisible: 4-bit sprites drawn through tiles marked RGBA with the palette on.
The RDP looks every 4- and 8-bit texel up then, whatever the tile's format;
the runtime does so for every game now. Too small a picture for the scores
to show: seen in the sheets of `moves` and `rooms-1`.

## The pause menu's background (2026-12-01)

On pausing, the game stops drawing the world and copies the last frame into
the depth buffer's memory with texture rectangles (code_8DC20.c,
func_80314BB0), then each frame copies it back behind the menu. The
runtime draws on the GPU, so the frame was not in memory and the menu had a
black background. gfx_f3dex2.c now reads the screen back into its frame
buffer's memory when a list loads a texture from it after switching to
other memory, and reads back what texture rectangles drew into that memory
when the list switches back (only the rows they covered: the first version
read back whole screens on every switch, including the depth clears, and
wrote past the depth buffer into the heap).
