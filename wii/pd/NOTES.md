# Perfect Dark: porting notes

Decomp: github.com/n64decomp/perfect_dark (MIT), commit 169ed48 (2025-03-15).
Version: NTSC final (`ROMID=ntsc-final`), the user's ROM "Perfect Dark (USA)
(Rev 1)", MD5 e03b088b…, SHA1 af8788ac…. The decomp's build makes the same
ROM byte for byte (checked 2026-11-21).

Related: github.com/fgsfdsfgs/perfect_dark, a PC port forked from the same
decomp (MIT). It has C versions of most of the handwritten assembly (below);
those can be taken with credit. Its other changes (little-endian asset
conversion, 64-bit pointers, its own renderer and mixer) are not needed on
the Wii, which is big-endian and 32-bit like the N64.

## Intake (PORTING.md, step 0)

| Question | Answer |
|---|---|
| Complete? | All C is matching and decompiled. Handwritten assembly: `lib/mtxasm.s` (matrices), `lib/rzip.s` (decompression), `lib/vm.s` (TLB paging), `lib/modelasm.s` (2000 lines, model drawing), `lib/lib_2f490.s`, `lib/rng.s`, `lib/getra.s`, `lib/segments.s`, `game/portalconv.s`, `game/mtxf2lbulkasm.s`, `game/rng2.s`, `lib/mp3/{util,lib_46650,lib_47550}.s`. The PC port has C for all but the two MP3 transforms (it decodes MP3 with minimp3 in its mixer instead) |
| Matches? | Yes (MD5 of the built ROM) |
| Graphics microcode | Rare's Fast3D variant ("F3DPD" in GLideN64): Fast3D numbering, 12-byte vertices whose colours are indices into a colour table loaded by `gSPColor` (0x07, `G_COL`), and `gSPTri4` (0xB1, four triangles per command, vertex indices 0-15). RDP commands standard. The runtime has Fast3D; this needs the two commands and the vertex format |
| OS layer | libultra with its own scheduler (`lib/sched.c`) |
| Audio | libultra's n_audio synthesizer (`lib/ultra/audio`, `n_*`), plus MP3 streams (speech) decoded partly on the CPU (`lib/mp3`) and partly by the audio microcode. The runtime has n_audio; MP3 needs a decoder |
| Overlays | Code is TLB-mapped: `lib` at 0x70001050, `game` at 0x7F000000, both stored compressed and inflated at boot (`lib/boot`, `lib/vm`). On the Wii the code is ordinary PowerPC code: no TLB, no paging. `.data`/`.bss` at 0x80059FE0-0x800AD1C0 can keep their N64 addresses |
| Memory | Needs the Expansion Pak (8 MB): N64 RAM 0x80000000-0x80800000; the Wii program goes above it in MEM1 (16 MB left) |
| Saves | EEPROM 16 Kbit (`osEeprom*`) and Controller Pak |
| Region | NTSC final |

## Status

- [x] Decomp builds from the ROM (step 1, by hand). Needs: MIPS binutils
      (toolchain/mips), IDO 5.3 and 7.1 by static recompilation (the decomp's
      own recipe needs libcapstone; built here with the newer
      ido-static-recomp from Pilotwings' checkout, copied into
      `build/recomp/5.3`, `build/recomp/7.1`), armips (compiled from source
      with g++ into toolchain/armips: no cmake here). setup.sh does not do
      it yet.
- [x] Wii build boots: Rare logo, Nintendo logo, the Perfect Dark logo and
      title text match the original (`attract`, all frames at or below 12
      until the port falls behind in game time at frame 1200: it draws more
      frames per second, as in Diddy Kong Racing).
- [x] Music and sound effects: the game's own n_audio synthesizer runs; its
      audio command lists are run by the runtime's audio_abi.c (an n_audio
      microcode interpreter after the PC port's mixer) and played at 32 kHz.
      Not checked by ear yet; the pole filter and Rare's opcode 0 are not done.
- [x] MP3 (speech, some music): the CPU part of the game's decoder runs with
      C for its bit-reading helpers (`pd_mp3util.c`, from the PC port); the
      frames themselves are decoded with minimp3 (public domain,
      `third_party/minimp3.h`) when the audio list asks for one (command
      0x07, `pd_stubs.c`), straight from the ROM. Runs without freezing; not
      yet heard.
- [ ] VI: the picture is mapped as a whole to the screen; Perfect Dark sets
      its own vertical start (the product-ID screen sits 20 lines higher than
      on the original). Needs the VI mode table (`vitbl.c`, not compiled yet)
      and the VI registers in the runtime.
- [x] Menus: title, START, the agent file screen, a new agent, the name
      keyboard match the original (`menus`, median diff 4.6). The test is
      bimodal (2026-12-07: 5.0, 5.2 and 28.9 on one build): now and then the
      START at frame 1300 is missed, the port stays in the laptop scene, and
      the menus are blurred over that scene (mean diff about 29).
- [x] Menu title bars, borders and the keyboard grid: drawn as quads at
      z = -10 with the projection's near plane at 10, so exactly on the near
      plane; the port's depth for them came out a hair below 0 and GX
      clipped them. The runtime now adds a tiny depth offset to perspective
      geometry (`NEAR_EPS`, gfx_gx.c). (Not a pixel-coverage problem, as
      first thought.)
- [x] Menu background blur: menus opened over no background (after the
      title, and the pause menu) show a blurred copy of the last frame. The
      game makes it with the CPU from the framebuffer in RAM
      (`menugfx_create_blur`), which the port never writes: the patch fills
      it from the frame on screen first (`plat_gfx_read_shown`). The
      reference (mupen64plus, Glide64) showed black there until its frame
      buffer emulation was switched on (`ref_set` in game.conf); with it,
      the original shows the same blurred scene. The 3D cable on the menus
      still has the wrong colours.
      Since frames are shown only once copied (2026-11-30), the blurred
      frame is sometimes a different one from the original's: `defection`
      at 2550 has a dark band at the bottom of the blur, `combat-sim-4p` a
      redder one. The menus themselves match. Not from the near-plane
      cutting (the same with `N64RT_NO_NEAR_CLIP`).
      `defection`'s last frames (4650-5100) also change from run to run
      with the same build: the walk goes a slightly different way, and frame
      4800 scored 18 or 113 in two runs of one build (2026-12-26). Judge
      this test by the frames up to 4500.
- [x] Full-screen effects (2026-12-24): the blur when hit or dazed (Escape's
      start), night vision, the infrared and X-ray scanners, the CamSpy's
      lens, the film effect of Infiltration's intro. The game copies the
      frame buffer over itself a row at a time; the port showed an old
      picture or black. `gadgets`, `film` and `camspy` cover them.
- [x] Guns, people and objects take the light of the place (2026-12-24):
      fog by the fog colour's own alpha. They shone in the dark.
- [x] Near clipping (2026-12-24): the game's microcode has none; walls the
      player stands against had holes (`-DN64RT_UCODE_NON`).
- [ ] Combat Simulator arena: once showed large black triangles near the
      camera; not seen again in a second run (positions differ by timing).
- [x] Saving: a new agent file on the Game Pak (16 kbit EEPROM,
      `N64RT_EEPROM_16K`); the file screens and the main menu.
- [x] Carrington Institute loads and draws like the original (`mission1`):
      geometry, mipmapped colour-indexed textures (their palettes sit after
      the image; the runtime now honours LoadTLUT's start entry).
- [x] Light glare: the game decides whether a light is visible by reading
      the N64 depth buffer in RAM at the light's pixel after the frame is
      drawn (the scheduler's "artifacts"). The runtime keeps depth on the
      GPU: when the display task ends, `pd_stubs.c` (`n64rt_gfx_task_done`)
      reads it there (`plat_gfx_peek_depth`, `GX_PeekZ`), converts it to the
      N64's depth encoding (`artifacts_calculate_unk04`) and writes it to
      those pixels. `mission1` matches the original on every frame (median
      7.8). Not yet seen: a light hidden behind something (should not glare).
      Lost from 2026-12-11 to 2026-12-23: the runtime had begun to clear the
      depth in mid-frame when a game asks (Rugrats needs it), and this game
      does so before drawing the gun. The lights are now read just before
      that clear (`n64rt_gfx_depth_clearing`); `mission1` median 4.1.
- [x] A Solo mission (`defection`): dataDyne Central: Defection, Agent: the
      briefing, the intro and the rooftop match until the walk (timing).
- [x] Combat Simulator (`combat-sim`): the menus and an arena load. The
      random seed comes from the CPU count at boot (main.c), so the spawn
      point changed from run to run in Dolphin (median diff 10-48). The
      test set `g_RngSeed` on both sides just before Start Game
      (2026-12-19), but the spawn still moved with any change to the
      runtime (12.4 / 74.1, then 26.0 / 88.6 with the RDP's noise levels).
      Traced on 2026-12-20 with `peek` lines on the seed: the menu draws 4
      numbers a step on both sides, the same values, and the arena's load
      (lv_reset) draws 80 before the spawn is chosen, whatever the timing.
      The two sides read a frame's values at different points of the
      menu's last step, though, so the frame poke left a different number
      of draws before the load (the original spawned at pad 6 of 12, the
      port at pad 10). The tests now set the seed with `pokeif` at every
      controller read while `g_MainChangeToStageNum` is set (the load
      pending, after the menu's last draw): same spawn, 8.1 / 35.6.
      `-2p` and `-4p` do the same.
- [x] Two players (`combat-sim-2p`): controller 2 joins with START,
      Challenges, Challenge 1, both start: the split-screen arena (top and
      bottom), both players moving. One view was white: for the second
      player the game points the depth image one player's screen before
      the buffer it clears, so the runtime took the depth clear (fill value
      0xfffc) for a colour fill. The runtime now treats such a fill inside
      the depth buffer as a depth clear.
- [x] Four players (`combat-sim-4p`): all four join, their four menus, the
      four-way split-screen arena draws in every quarter (frames differ from
      the original by timing).
- [x] Every arena of the Combat Simulator, in split screen
      (`arena-<name>`, 16, written by `tests/gen_arenas.py`; 2026-12-25).
      Many of the original's pictures are black but for the HUD: Mupen shows
      the frame buffer before the views are drawn. The port's never are. All
      pass, logs clean; the starts match where the original's picture is
      whole, then the players and the challenge's opponents drift apart.
- [x] The pause menu (`pause`): START in the Carrington Institute, the
      blurred level behind the menu, its tabs, resuming: every frame matches
      (median 8.4). The tabs' arrowheads animate (their middle point moves),
      so they differ from frame to frame, not between port and original.
- [x] Hi-Res (`hires`): pause, Options, Video, Hi-Res on; the Carrington
      Institute then drawn in high resolution matches the original. (The
      menus' stick: a push of 10 frames moves the cursor two items.)
- [x] Weapons (`defection-fire`): firing the Falcon 2, tracers, cartridge
      cases, reloading. The guns and metal surfaces are environment mapped
      (G_TEXTURE_GEN: texture coordinates from the normals and gSPLookAt);
      the runtime had no texture generation, so the gun was flat dark and a
      metal beam on the rooftop was missing. Now done as the microcode does
      (`load_vertices`); `mission1` went from median 8.6 to 4.1 with it.
- [ ] Controller Pak, Transfer Pak, Rumble Pak: reported absent (stubs).
- [ ] First hardware run (2026-11-29): locked up just after launch. The
      runtime dropped task completions sent while the scheduler's queue was
      full (after a GPU stall), and the game waited for them for good. Now
      held and sent when there is room (commit 7aae326; reproduced in Dolphin
      with N64RT_FAKE_GPU_HANG). What stalled the GPU is not known; the hang
      report now names the last thread, its pc/lr and the task in flight.

## The Wii build

- `pd_asm.c`: C for the assembly the decomp has no C for: Rare zip (raw
  deflate, the decoder from DKR's port), segment addresses, TLB paging (not
  needed), rng2, `mtx_f2l_bulk` and `portal_convert_coordinates` (after the
  PC port), the MP3 helpers (stubs: silent).
- The decomp's own C stand-ins are used: `lib_2f490_c.c`, `modelasm_c.c`,
  `mtx_c.c`, `rng_c.c`.
- `pd_stubs.c`: microcode symbols, the audio interface (silent), the Pak
  stubs, RDP status registers, the crash screen's thread, `_Printf`, and a
  hang-report hook (the scheduler's state).
- Not compiled: data segments the game reads from ROM and indexes by their
  N64 link addresses (`textureconfig.c` at 0x02000000, `mpconfigs.c`,
  `firingrange.c`); their symbols keep their N64 values.
- The game's `strcmp`, `strncpy`, `random`... (lib/str.c, rng) are renamed
  (`pd_*`): as globals they replaced the C library's, and libogc's file
  layer broke on them.
- Runtime: F3DPD (`N64RT_UCODE_F3DPD`, selected by `n64rt_f3dpd_text`, an
  alias of `gspTextStart`), 8 MB of N64 RAM (`N64RT_RAM_SIZE`), the frame
  size taken from a full-width scissor (576x480 in high resolution), IA16
  palettes, tiles wider than their line.
- Test clock: `g_Vars.thisframestartt` (0x80099fd8), which changes on every drawn frame (`lvframenum` stops in the menus).
  The game-time clock (`clockstep g_Vars+0`, `diffframe60`) was tried on
  `defection` (2026-11-21): no better. The intro's camera is still at a
  different point by the rooftop, probably because frames slower than half a
  second (loading) count as one step on both sides, which do not load
  equally fast.
- Static checks (`static_checks.py pd`): one fix, the MP3 player's second
  channel (`mp3.c`, a `[1]` array read at index 1); the rest are in
  `checks-reviewed.txt` with reasons.

## Decomp patch (`decomp-wii.patch`, all under TARGET_WII)

- `src/lib/boot.c`: no copying or inflating of lib, .data and the inflater,
  no TLB, no FPU setup (they are linked in place).
- `src/lib/vminit.c`: no game code to load; `g_VmMarker` (the heap's end) is
  computed as for 8 MB.
- `src/lib/audiomgr.c`: the reverb tables were arrays local to a block that
  the synthesizer kept pointers to past its end (now `static`); the AI
  length is read with `osAiGetLength` rather than the register.
- `src/lib/main.c`: the "task done" message main_tick hands the scheduler
  was a local variable read after main_tick returned (now `static`; the
  game stopped after the Nintendo logo).
- `src/lib/sched.c`: a task is recorded as running before it starts (it
  finishes inside the start call here).
- `src/lib/mp3.c`: a copy from a physical address (made a KSEG0 address).
- `src/lib/mp3.c`: also a restart flag for the Wii's MP3 decoding, and the
  second channel's buffer address read through the struct's address (the
  array is declared `[1]`; GCC would read index 0).
- `src/game/camdraw.c`: an unused function with the same name as a used one
  in filelist.c.

## Missions by poke, and the sky (2026-12-03)

Tests `villa`, `chicago`, `crashsite`, `deepsea` play `defection`'s
script with g_MissionConfig's stage (+1) and stage index (+2) poked during
the briefing (frame 3150; Accept at 3200 loads the mission). All four load
and play; frames differ mostly by timing.

The sky is drawn by sky.c as raw RDP triangles (G_RDPHALF_CONT): the
runtime draws them since 2026-12-02. Two faults left, both
seen in `villa`:
- The clouds were faint (fixed 2026-12-03: W's 0x7FFF counts as one half
  in the perspective divide; at 32767 / W the texture came out twice too
  large and washed out; `villa` typical diff 33 -> 20). Before: the cloud
  texture (64 x 64 IA8, combiner
  (SHADE - ENV) * TEXEL0 + ENV, one cycle, opaque, shade white, env
  0x46A0FF) comes out at about half the original's contrast. Texel decoding,
  blending and alpha checked: not those. Not yet found.
- Frame 3450: pink horizontal stripes over the sky. Other raw triangles
  that frame use tiles 1, 2 and 4 with W -32767 and black shade; one is a
  4-bit colour-indexed texture with TLUT mode off. With TLUT off the RDP
  reads a CI texel as intensity; the runtime looks it up in a palette
  (garbage). Also, W negative is not handled by the rasterizer (it takes
  no perspective divide then). Next: decode CI as I when TLUT is off, and
  look at what draws those triangles (suns, flares?).
  Fixed the same day: gfx_f3dex2.c decodes a CI texture as intensity when
  TLUT mode is off; the stripes are gone and the clouds show (frame 3450).

## The opening on the Wii (2026-12-05)

The Wii showed flicker and broken graphics in the opening (Joanna at her
laptop on the helipad). Test `intro` leaves the game alone through it
(shots densest around the laptop, frames 1950-2250 on the port's clock). In
Dolphin, strict mode included, the scene draws correctly; the differences
from the original are timing (the attract sequence runs at another pace).
The same test is prepared for the Wii (`hw-test.sh prepare pd intro`): its
screenshots will show what breaks there.

## Junk in a new level's first pictures (fixed 2026-12-26)

Air Force One began with wrong colours all over the level and 19 "unhandled
display list command" lines, on every run of one build and none of another.
A list's first commands move drawing from the last frame buffer shown to the
new level's; the runtime took that for leaving a picture half way, and at the
first texture read from the old buffer's memory copied "its" picture back
there: over the new level's models, which load to that place. It needed the
later of the two buffers to be the lower one, so timing decided. The runtime
now copies back only a picture that is still on the GPU (`pictureFb`).

## White door plates (fixed 2026-12-25)

The metal plates on the Carrington Institute's doors were white instead of
blue. They are 4-bit texels in tiles marked RGBA, drawn with a palette; the
RDP looks those up whatever the tile's format, and the runtime does so now
for every game. The test `ci-door` shows the office's door on both sides (the
original's camera has passed it by frame 1320, so it shoots every frame from
1303). Comparing whole tests does not show it: two runs of the same build
differ by more, as the menus and the walk fall on other frames.

## The C beside the assembly, and random numbers (2026-12-27)

`wii/pd/tests/check_asm_c.py <dump>` runs the handwritten model and matrix
code and the port's C for it side by side (PORTING.md, step 3).
`modelasm_c.c` and `mtx_c.c` now give the assembly's results to the last bit;
before, sums in another order and other rounding left small differences.

`RANDOMFRAC()` turns an unsigned random number into a fraction. The game's
compiler converts it in two roundings, GCC in one, so half of all fractions
were off in the last digit. `constants.h` converts the original's way.

`wii/tools/shadow/shadow_check.py pd` then finds no difference in the
functions it reaches, apart from what `shadow.conf` skips with its reason.

With made-up arguments 5,277 functions get through and 129 differ in some
calls. One was a fault: `rng_set_seed` and `rng2_set_seed` take a `u64` and
their callers declare a `u32` (the original's are assembly, one register). On
the Wii the seed became the upper half, with a leftover in the lower. The
second one crumples an object that is destroyed (`obj_deform`) and a person
killed by an explosion (`chr_disfigure`): it is set from each corner's place,
so that corners in one place take the same random step and the surface stays
whole.
Both take 32 bits now. The others: counters and queues of the port's own,
negative numbers into unsigned, and values the game never has.

`uninit_check.sh` with `MAYBE=1` names one use the original has too: the
smaller versions of an I8 texture the game shrinks itself (117 textures) add
`br8`, a byte nothing sets (`tex_shrink_non_paletted`). On the N64 it is a
leftover on the stack. Worked back out of the finished textures in 27 memory
dumps of the original, it was 0 for all of them but two in one dump (128). The
port's is always 0.

## Tiny gaps in the sound in 240p (2026-12-30)

`defection+speed+240p+60fps` on the Wii: 47 gaps in a minute, most of about 10
samples. A tick makes 736 samples whatever the TV mode: 22,016 a second at
240p's 59.83 Hz, where 22,020 are played. The reserve drained by 4 samples a
second and then stayed empty. The Wii build plays at 22,000 Hz (1.6 cents
lower), so the game stays ahead and its own rule (`somevalue > 248`) holds the
level. Dolphin does not show it at 480i.
