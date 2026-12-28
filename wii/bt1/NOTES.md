# BattleTanx: porting notes

Decomp: github.com/TheGh0stShip/BattleTanx, commit 093a4fd (2026-10-30),
GPL-3.0. Version: USA Rev 0 (`NBXE`), SHA-1 535860d9…, 8 MiB. The user's ROM
is in the repo root; the decomp is cloned to `bt1-decomp/` (git-ignored).
Global Assault, the sequel, is in `wii/bt2/NOTES.md`; same author, same
engine, same build method.

Boots to the title screen in Dolphin (2026-11-30); see Status.

## Intake (PORTING.md, step 0)

| Question | Answer |
|---|---|
| Complete? | Yes: 1,738/1,738 functions and all initialized data match (`docs/VERIFICATION.md`). No asm left in C. Handwritten assembly: `src/boot` (3), `src/code/runtime/install_exception_vectors.s`, `src/libgcc` (1), `src/libultra` (19): none needed with the runtime |
| Matches? | `make rebuild-rom` splices each freshly compiled unit into the retail image and checks the whole ROM hash. Toolchains: KMC GCC 2.7.2 for nearly all game code (1,389 units), IDO for 156, SN GCC for 4; many units need the decomp's assembly "normalizers" to match, which only matters for the N64 build |
| Graphics microcode | F3DEX 1.21 (the string is in `src/code/data/data_80145210.c`; the text itself is in a binary gap). The runtime already has F3DEX 1.x (Snowboard Kids, Pilotwings) |
| OS layer | libultra in C (`src/libultra`), replaced by the runtime |
| Audio | libultra's classic `al*` library: sound player and compressed sequence player (`alCSP*`), in `src/libultra/al_*.c`. Its command lists go through the runtime's synthesizer, as in PD |
| Overlays | None: one code segment, ROM 0x1000..0xD7040 at VRAM 0x80071000..0x80147040 |
| Memory | 4 MB. BSS runs to about 0x80400000 (the colour framebuffers end there: `D_803DA800`, 320x240x2 below the top) |
| Saves | Controller Pak (`osPfs*`), Rumble Pak (`osMotor*`) |
| Region | US |

## The build problem, and a plan for it

There is no linked ELF. Each source file is one function (or one data
object), compiled on its own and compared with its byte range in the ROM.
Everything outside the C, including most initialized data, stays as 236
binary gaps in `config/us/splat.yaml`. Units name globals by address, either
directly (`extern f32 D_800747F4;`) or through asm labels
(`extern s32 gGameTicks __asm__("D_801B4AA8");`). 1,735 distinct `D_8…`
names are used. Initialized data also holds pointers written as integers
(`{ 0x80135F04 }`), and some point into the code segment
(`0x800710D4`): those are function pointers.

So the usual approach (link the decomp's ELF's data) has no
ELF to start from. Plan:

1. **Same-address image.** Keep the N64's memory layout on the Wii, at the
   same addresses. Wii MEM1 is 0x80000000..0x81800000 too. Reserve
   0x80071000..0x80400000 for the N64 image. Load ROM 0x1000..0xD7040 there at
   boot and zero the BSS above it. Link the Wii program itself above
   0x80400000. devkitPPC's `rvl.ld` supports this with
   `-Wl,--section-start,.init=0x80400000`, and libogc's MEM1 arena starts
   after the program's end. Check that the Homebrew Channel loads such a DOL
   (it loads each section at its own address). Every `D_8XXXXXXX` symbol becomes
   `--defsym D_8XXXXXXX=0x8XXXXXXX`. Pointers stored as integers in data are
   then right with no relocation. The data units' own definitions are left out
   of the link, because they match the ROM bytes exactly. Named data objects
   without asm labels get their addresses from the unit's base address
   (`matching_data_units.tsv`) plus the symbol's offset in its compiled object.
2. **Function pointers in data.** At each N64 function's start address in the
   image, write a PowerPC `b` to the Wii function with the same name, then
   flush the instruction cache. The whole program is within the ±32 MB branch
   range. `config/us/recomp_function_boundaries.toml` lists every function
   (name, vram, size). The Wii symbol is `func_<VRAM>` where the source
   uses an asm label, and the plain name otherwise (libultra). Build the
   table from the linked ELF's symbols in a second link pass.
   A call through any N64 code address then lands in native code. The
   catch: `&func` taken in C gives the Wii address. Comparing that with a
   stored N64 address fails, so look for such comparisons (static_checks).
3. **Compile everything else with devkitPPC.** A trial on 2026-11-30 had 1,388
   of 1,389 game files compile cleanly with `-fsyntax-only -std=gnu89`. The
   exception is `src/code/assets/load_level_data.c:253,255`, which assigns
   through casts (`((void *) hdr->objects) = …`, a GCC 2.x extension): patch
   with `TARGET_WII`. Only one absolute register is used: PI_STATUS
   (0xA4600010), in two places.
   A real compile (`-c -O2`, 1,372 of 1,388 objects built) finds more:
   - 23 files pin locals to MIPS registers
     (`register s32 i __asm__("$3");`) to match the original allocation.
     Strip `__asm__("$…")` from `register` declarations at build time (a sed
     pass). In six files two variables
     share one register: `find_ai_route_step.c`,
     `ai_select_owner_target_member.c`, `initialize_route_search_state.c`,
     `ai_unit_type_parameters.c`, `update_effect_kind_5.c` and
     `update_morphing_effect.c`. That is only safe if each is written before
     it is read and their uses do not overlap: checked for all six (it is).
   - `src/code/debug/debug_port_send_command.c:17` has `__asm__("break 1")`:
     guard it out.
   A partial link of the 1,372 objects (2026-11-30) leaves 1,805 undefined
   symbols:
   - 1,695 `D_…`: the image's defsyms;
   - 104 `func_…`: functions defined in assembly (the debug-port PI helpers
     in `src/boot`, libultra's `.s`) or called by address but defined under
     their real names. For these, `--defsym func_X=<name>` from the boundary
     list, with the runtime's implementation where it is libultra;
   - libc only: `memcpy`, `memset`, `strlen`, `sqrtf`, `__udivdi3`,
     `__floatundisf`.
   No `os*` names are referenced directly: game code calls libultra by
   address too.
4. **File-local `static` variables** get Wii addresses. Check that no data
   holds N64 pointers to them (any integer pointer in data that resolves to no
   `D_` symbol or function).

Byte order and ABI are not a problem: both machines are big-endian ILP32, and
the struct layouts in the decomp (explicit padding, fixed-width types) carry
over.

## Status

- [ ] Step 1 (the decomp's own matching build) skipped: the Wii build does
      not need it. The decomp's CI checks the match; `data_addrs.py` checks
      every data unit variable the build places against the user's ROM.
- [x] The build (`Makefile`): all 1,389 game files and libultra's players
      compile; `data_addrs.py` places 218 data unit variables (all checked
      byte for byte), `gen_syms.py` provides 1,695 `D_` addresses and the
      `func_` names, and 1,576 N64 function addresses get trampolines.
      `bt1.ld`: libultra's boot variables (osTvType, osResetType, osMemSize
      at 0x80000300/30C/318) and the microcode address. `bt1_stubs.c`: the
      image, the trampolines, low memory (D_80000400 is a Wii buffer: the
      game clears 0x80000400-0x80070C00 and uses it as a heap), alInit's
      alGlobals, the Rumble Pak, the assembly helpers.
- [x] Boots (2026-11-30): title screen drawn correctly, music task running,
      30 frames a second.
- [x] The attract mode's 3D demo draws: the city, cars, tanks, the Battle
      Tanx billboard (`attract`, 2026-11-30). The "grey screen" seen first was
      smoke covering the view.
- [x] The dense grey "smoke" over the attract demo was the level missing
      (float arguments, below); the demo's city now draws as in the original.
- [ ] The port reaches the title one cycle later than the original (the
      legal screen is still up at retrace 200), so the demos are not at the
      same moments; a test that compares the 3D scenes needs them in step.
- [x] Input and menus (`menus`, `to-battle`): START at the title, the
      Controller Pak notice (none present), Game Setup, Campaign, the story
      intro pages, all matching the original apart from fade timing.
      `draw_filled_rectangle` read its colour arguments as an array from
      `&red` (MIPS stack slots; registers on the Wii): every filled box had
      random colours (full-screen blue and green over the story pages).
- [x] The "No Controller Pak" screen's dark blue panel was the same
      colour-argument bug; it is black now, as in the original.
- [x] A battle (`battle`): the first campaign level, Ground Zero, draws as in
      the original (street, buildings, barrels, cars) once three functions'
      float arguments were fixed (below). Before, the level was missing:
      every level object's matrix had x = y = 0.
- [x] Two players (`versus-2p`, 2026-11-30): Game Setup with Players 2
      (Annihilation), team alignment, gangs, the map, the split-screen
      battle with both tanks driving and firing, the battle stats; the same
      screens as the original throughout (the battle's outcome drifts late,
      as the random state follows timing). The menu takes D-pad presses of
      about 12 retraces; shorter ones are missed.
- [x] The objective text ("DESTROY 5 TANKS") and the 3-2-1 countdown are
      drawn; the port reaches them about 80 retraces later than the original,
      which is why the battle test's frames show different moments.
- [x] The tanks' colours: the player's tank (and the attract demo's) was
      yellow, the original's grey. The game loads its team colours'
      palettes into TMEM once and picks one per tank with the tile's palette
      number (a per-frame `f5400800 00594160`: palette 5). The runtime took
      every palette from next to the last LOADTLUT's address, so palette 5
      was 232 bytes of something else. It now keeps TMEM's palette half as
      the RDP does (`g.tlut` in gfx_f3dex2.c). Found with N64RT_TEX_TRACE
      (each decoded texture with its average colour) after `peeksum` showed
      the game's memory matched the original's.
- [x] The enemy units' positions differ (units 1-3, 0x802D8688 on): not a
      bug. The random generator's state (0x80139610, func_800F38F4) already
      differs at frame 500 on the title screen: the game's randomness
      follows boot timing (the emulator's count against the Wii's clock),
      so spawn points differ between any two runs that are not
      cycle-identical.
- [x] `make STACKCHECK=1` (GCC's stack protector, as Global Assault's):
      no stack overruns in the battle test.
- [x] Controller Pak (`pak`, `pak-create`): found, "Create BattleTanx Note",
      created, as in the original. The game tests CONT_CARD_ON in the
      controller status before osPfsInitPak; the runtime now reports it in
      builds that link contpak.c. libultra's pak file system is built from
      the decomp (PAK_KEEP in the Makefile). Whether the pak image reaches
      the SD card cannot be checked in Dolphin here: the test harness stops
      Dolphin without the SD folder sync. Check on a Wii.

## Test clock

`tick_addr` is the scheduler's retrace count (0x8014E2B8), so script frames
are retraces. The game's own frame clock, `gClockStartTime`
(`update_game_clock`), runs only in battles (the title screen waited more
than 10 s without it, which the watchdog took for a hang). The menus' frame
index `D_803276D8` runs only in menus. The render state's `active` task is
cleared after each frame, so it changes twice. Script frames are counted at controller reads (`n64rt_count_steps_at_poll`
in `bt1_stubs.c`), as the reference player counts them; counted at every
retrace, the port ran about 80 retraces behind (the attract test then
diverged from frame 200; now it matches to 400). The drawback of retraces:
the watchdog cannot tell a stuck game thread while the scheduler still
counts. The hang report adds the clock, the game mode and the render state
(`n64rt_game_report` in `bt1_stubs.c`).

## Floats passed as integer bits

On MIPS o32 a float argument that follows an integer or pointer argument
travels in an integer register, so a function declared `(void *, s32, s32)`
and one declared `(void *, f32, f32)` receive the same bits. The decomp
uses that: `set_planar_yaw_transform` (func_800A76BC) and
`set_yaw_transform` (func_800A7744) take s32 and store the bits as float
translations, while some callers declare f32; `try_place_unit`
(func_8009FEE0) takes floats and one caller passes s32 bits. On the PowerPC
floats go in float registers. The patch points those callers' declarations
at wrappers in `bt1_stubs.c` that convert. To find more: for every
`__asm__("func_…")` name, compare the parameter types of all its
declarations; a position that is a float in one and an integer in another
is this bug. A wider scan (plain `func_…` declarations too) found five
more: `scale_display_list_vertex_colors` (copy_model_leaf passed the scale
as s32: the tanks' vertex colours stayed at half brightness),
`apply_unit_damage` (update_tank_drive passes a float as the attacker),
`ai_set_indexed_float` (1.0 passed as bits), `try_place_unit` (from
update_tank_drive too) and func_800A77D4 (the pulse effect). All have
wrappers in `bt1_stubs.c`.

## Found while booting

- **Busy waits on globals.** The game waits in loops like
  `while (D_80125764 != 0) {}` for flags other threads change. KMC GCC
  reloaded the variable; GCC reads it once and spins for ever (a branch to
  itself in the Wii build). Four were found: `wait_for_graphics_idle`,
  `build_audio_frame_task`, `claim_free_framebuffer_slot` and
  `init_runtime_color_record`. Each is patched with a volatile read. To find
  more: in `powerpc-eabi-objdump -d` of the ELF, a branch to its own
  address in a `func_` (the idle thread's `func_80077A38` is meant to spin).
- **Wave tables in the cartridge's address space.** Sample data addresses
  are 0xB0xxxxxx (the PI bus); the runtime's synthesizer read them as RAM.
  `sample_ptr` (audio_naudio.c) now maps 0xB0000000/0x10000000 addresses to
  ROM offsets.
- [x] static_checks.py (2026-12-01, source checks only: no N64 ELF):
      three path/sort tables and a matrix bank declared `[1]` but indexed
      get their real sizes under TARGET_WII (GCC may assume a `[1]`
      member is only reached at 0, as in Pilotwings 64); the rest are in
      checks-reviewed.txt.
- [x] versus-2p (2026-12-04): the AI never gave its tanks orders, so in a
      battle they stood still, never fired, nobody lost a tank and the
      battle never ended. `ai_set_indexed_float` and its two siblings
      (ai_indexed_float_accessors.c) take a u8 index; their callers declare
      it s32/u32 and pass parameter keys like 0x1002. The MIPS callee masked
      the key to its low byte; GCC on the Wii trusts the caller to have
      narrowed a u8, so the write went to `values[0x1002]`, 16 KB past the
      unit, and the AI's play scripts never saw parameter 2 (they wait for
      it at play 3, state 1). The accessors take u32 and mask under
      TARGET_WII. `static_checks.py`'s new param-type check finds the rest
      of this kind (the remaining BattleTanx hits only store bytes).
      The test also pokes the random seed at frame 1880 to the original's
      value (the menus step it a different number of times: the seed
      `D_80139610` only moves when called), so the battles line up: frames
      to 2640 now match (diff under 10). Later the battles drift: one pair
      of tanks links 10 retraces later than in the original (an anchor
      that flickers), not chased further.

## Four players (2026-12-25)

`versus-4p`: Players 4, all choosing, driving and firing. The split screen
in quarters matches the original up to the fight (diff 2.5-4.5) and holds 30
pictures a second in Dolphin, as with one and two players: the game has no
cap for more players. From about frame 2100 the pictures part, and that is
no fault: the test's frames are the game's own updates, and with four players
the original (in Mupen) makes about 9 a second, the port 40. Ten frames are
1.2 s of the battle there and 0.25 s here (`gClockFrameScale`, 0x801257B0: 3.4
against 0.75; game ticks at 0x801B4AA8), so at the same frame the computer's
tanks have driven far there and hardly moved here. Per tick they drive about
equally fast (9 and 8.5 units for unit 11) and hits cost the same 17 and 40.
Compare such a fight by the ticks, not the frames.

Slow stretches (2026-12-26, `speed-4p`): for up to ten seconds the battle ran at 6
to 9 pictures a second, in Dolphin too. The frame's main list of commands
has room for 4096 (0x8000 bytes; `finalize_runtime_frame` compares and does
nothing), and a busy place with four views needs more. The second of the two
buffers ends where the short list that starts a frame begins
(0x8031AFF0), so the drawing ran on into it and began the frame again, 17
calls deep (358,000 commands instead of 21,000), until the runtime's limit.
`initialize_runtime_buffers` gives the lists four times the room on the Wii.
BattleTanx 2 is laid out the same way and has the same change. On the Wii
`speed-4p` holds 30 with it in both games (2026-12-26).

With the 60 fps setting as well it fell to 20 new pictures a second in busy
places, on the Wii and in Dolphin, though the game still swapped 30 times: see
BattleTanx 2's NOTES.md, last entry (fixed in the runtime, 2026-12-26).
On the Wii with that fix (2026-12-28, `speed-4p+240p+60fps`): 30 throughout,
35.8 pictures a second on the TV on average. 39 of the 51 seconds counted
had no in-between pictures: three slips stopped them, and each stop lasts
twice as long as the last, up to 16 seconds (`PACE_HOLD_MAX`,
gfx_f3dex2.c). Working out a frame's drawing took 8 to 11 ms of its 33 then,
plus 1 to 2 for the in-between picture; what the game itself needs is not in the log.

## Palette lookups (2026-12-25)

The menus draw one 4-bit intensity tile with the palette on (frame 477 of
`menus`). The RDP looks such texels up, and so does the runtime now
(PORTING.md, "grey and dim"). Nothing visible changed: the thirteen pictures
of `menus` are the same to the pixel.

## A byte of a number under its own name (2026-12-27)

`D_80327EEF` of `D_80327EEC`, the fade of the tank choice
(`draw_unit_select_screen`): a frame late, and past its end at the last step.

Each is a variable that begins in the middle of another. GCC takes them for
two, and read the part before the whole was written: the value of the frame
before. One name under `TARGET_WII` (`#define PART (((u8 *)&WHOLE)[3])`);
`static_checks.py`'s two-names finds them.

## 8 and 16-bit results and arguments (2026-12-27)

A function that gives a `u8` or `s16` leaves the rest of the register as it
is: its compiler (a GCC) let the caller cut the result down, by the caller's own
declaration, and the function its own narrow parameters. GCC on the Wii relies
on the other side having done it, and where a file declares a function
otherwise than its definition nobody does. 43 such results and 390 arguments
in the source here; `narrow.mk` (`wii/tools/narrow_calls.py`) cuts each at the
call while the game is built. One fault known to have come of it:
the random numbers (`next_random_u32`, declared `u16` where it is used) went
into sums like `rnd * 0x157C / 65535 + 0x3872` with all 32 bits, so the speed,
size, turn and colour of many effects were garbage on the Wii (seen in the
Wii's code for `spawn_effect_kind_29_at_offset` and others like it).

## The function check (2026-12-27; PORTING.md, step 3)

281 functions run beside the original's in frames of the tests, 3 different
(the tool's, addresses it does not know); 1,256 with made-up arguments, 17
different. Two of those were faults, the rest are values the game never has:

- **Lamp posts vanished when they went down.** A matrix here has a 17th word,
  the address of the converted matrix (0: not converted yet), which
  `add_render_bucket_entry` fills in and uses. `draw_transformed_object_segment`
  (level objects falling over) declares 16 words and an `unused = 0` of its
  own, which is that word on the N64's stack. On the Wii another matrix's
  first number lay there and was taken for an address. 17 words under
  `TARGET_WII`; test `lamp-posts`. Every other matrix in both BattleTanx
  games has its 17.
- **Tanks in the title's demos.** `spawn_unit` has an `else` the original does
  not (`bnez` at 0x80097990 leaves the whole `if`): a tank placed by a
  recording got 0x10 where the original leaves 0x80, the kinds of things
  `update_tank_drive` lets it collide with. Written out under `TARGET_WII`.

## Explosions and flashes by the wrong clock (2026-12-27)

`func_8007B268` gives the game's 64-bit clock (`gClockPreviousTime`): on the
N64 its upper half in v0, the lower in v1. Its C returns an `s32`, the upper
half, and matches because the compiler loaded the lower one into v1 for a
read whose value is thrown away. Nine effect functions declare it as `u64` and
use the lower half: when an effect began, how far along it is. On the Wii
that was whatever lay in the register. Fireballs, burning debris, the white
flash and the nuclear explosion of the opening battle were missing, with grey
haze in their place. It returns both halves under `TARGET_WII`; `attract`
shows them at 1000 and 2000. `static_checks.py` (return-type) found it; the
function check cannot, since its C puts the lower half into v1 too.

`draw_marker_entity` (the markers on the ground) hands its position to
`set_yaw_transform` as a struct, which takes three numbers: the same registers
on the N64, one address on the Wii. Only with the cheat that makes the markers
spinning models (`D_80135776`). `static_checks.py` (struct-arg) found it.
