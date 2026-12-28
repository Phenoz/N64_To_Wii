# Rugrats: Scavenger Hunt: porting notes

Decomp: github.com/TheGh0stShip/Rugrats-Scavenger-Hunt, commit 970beb7
(2026-10-25). **No licence**: there is no LICENSE file, unlike the same
author's GPL-3.0 BattleTanx decomps, so all rights are reserved;
TheGh0stShip allowed the use of all their decomps on 2026-12-10. Public
with the rest: in `setup.sh` and the README since 2026-12-14. Version: USA, SHA-1
fb2a62f1625630d6f0beb5fd00a32e12155d50e8, 16 MiB. It was never on the Wii's
Virtual Console. The decomp is cloned to `rugrats-decomp/` (git-ignored).

Status (2026-12-13, later): the checks Dolphin can give before the Wii
(PORTING.md, steps 4 and 7), all clean; nothing needed fixing.
- Strict pass (`N64RT_STRICT=1`: the MMU, the data cache, one CPU thread)
  on `boot`, `play`, `reptar`, `zone`, `pick`, `win`, `options`: all pass
  with clean logs and the normal runs' scores, frame for frame, except
  two of `boot`'s (800: 6.0 against 5.1; 1500, in the drifting opening:
  54.9 against 52.2).
- Software renderer (`N64RT_GPU=sw`, the Wii GPU's own rules) on `play`,
  `pick`, `zone`, `options`: all pass with clean logs. Every frame that
  matches in Vulkan matches here (`play` 2.9 / 10.3, `pick` 3.0 / 8.9,
  `options` 6.5 / 6.6; `zone`'s zone frames 2.6-4.7), and the frames
  that differ are the same ones, for the same reason (the random numbers).
- `wii/tools/static_checks.py`: 10 findings, none a fault on the Wii
  (`checks-reviewed.txt` says why for each: dead or dropped callers,
  another file's struct, an animation table the Wii build indexes right).

Status (2026-12-13): the mini-game, the bigger boards and the options.
Tests, all passing with clean logs:
- `pick`: "Pick A Toy", the two-player mini-game. It starts in Pirate
  Treasure Hunt when a baby lands on a square holding exactly one other
  baby (`func_80024DF8`; Angelica's Temple has another event there, and
  Reptar Rally never sets it). The test sets Chuckie's square bytes
  (record +0x13C) to Tommy's before Tommy's landing, and Chuckie's
  controller (+0x11C, -1 for the computer) to controller 2: a computer
  picks its toy with the second random number generator (`func_80023360`,
  below), a player with a press. Toys are picked with the C buttons
  (left, up, right: cannonball, sword, flag); each beats one other.
  Passes with every frame matching: median 3.0, worst 8.9.
- `medium`, `large`: Angelica's Temple on the bigger boards (the stick
  right in the board size row), the spin, and Tommy walking the room.
  Both pass with every frame matching (2.5 / 6.0).
- `trade`: a toy card in Angelica's Temple: the steps left set to 0 on
  the start square (Trade For A Toy Card), A, the card (Bring Angelica
  Here) for 6 cookies, then Grandpa's, Spike's and Angelica's turns.
  Passes, median 15.2: the trade matches (2025-2300, 1.9-5.5); the
  computer characters' turns run shorter in the port's run from 2325, so
  Tommy's next spin comes earlier (the random numbers, below).
- `options`: the Options page (Sound and Music Volume, Hidden Squares
  switched on, the credits to their end). Passes, every frame matching
  (6.0-6.5, the book pages' usual level).

Status (2026-12-12, later): all three boards and the end of a game, with
computer players. One fault fixed on the way (Reptar Rally's zones,
below); otherwise what differs from the original is the reference
emulator's timing. Tests (PORTING.md, step 4), all with clean logs:
- `pirate`: Pirate Treasure Hunt with Chuckie as a computer player, a
  whole round. Passes, median difference 4.7, worst 72.9: the intro at
  1500 (the clock), Chuckie's turn 2650-3100 (the random numbers, below);
  from Tommy's next spin, 3150, the runs match again (2.4-4.7).
- `reptar`: Reptar Rally (it needs four babies: Chuckie, Lil and Phil as
  computer players), a whole round with the rainbow key and the zone
  choice. Passes, median 15.9, worst 88.6: Tommy's turn matches
  (1500-2600, 2.1-7.2, but 2000, the camera pulling back a step apart),
  the computer turns after it do not (2650-3550, the random numbers).
- `zone`: Reptar Rally with the wandering Reptar figure set onto Tommy's
  next square: "Moving To Nearest Entry", the computer turns, and Tommy
  in another baby's zone. Passes, median 4.7, worst 85.4: the computer
  turns differ (2400-2900), Tommy in the zone matches (2950-3550, 2.3-4.1).
- `win`: the end of a game. Tommy's four statue pieces are poked found
  (his record, at 0x802516C0 in both runs, holds them at +0x1AC with the
  top bit set while missing) and the steps left (`D_800529F8`) set to 1:
  one step, A, Babies Win!, the closing scene, the Game Setup menu, and
  the demo the menu starts after 600 idle steps. Passes, median 5.7,
  worst 67.0: Babies Win! and the closing scene run ahead in the original
  (2700-3800, the clock), the demo's computer players go elsewhere
  (4700-6200, the random numbers); the landing and the menu match.
- Fixed for them: in Reptar Rally a baby's zone made the board renderer
  (`func_80026824`) read through a null room table and a null `rect`
  (addresses 0x264C and 0xA), which faults on a Wii. Found by `logcheck` in
  `reptar`, guarded at first; the real cause is below ("Where the decomp's C
  is not the game's").
- The game has no save (no Controller Pak or EEPROM code; the ROM
  database says the same): it probes controllers only for Rumble Paks
  (`osMotorInit`), which the runtime gives from the settings.

How a turn goes, for writing tests: the spin gives the steps
(`D_800529F8`); the stick turns the baby (left, right) or walks a square
forward, about 8 frames held for one (a longer hold walks on); once the
steps are used, A takes the square's event (an A icon shows) and the turn
passes on. The computer players then take their turns by themselves.
Pirate Treasure Hunt and Reptar Rally start from character select with A
adding computer babies and START; Reptar Rally offers START only with all
four. Reptar Rally's main path is a ring of 24 squares (`D_80052AF8`,
types named in `func_8002BD44`); Tommy Entry is square 19.

The reference emulator's timing, two ways:
- Its retrace lasts about 3.5% more CPU-timer ticks than the N64's
  (about 811,000 `osGetTime` ticks against 783,500; by step 400 of the
  opening the game counts 1247 sixtieths of a second against 1207
  retraces, the port 1201 against 1200). The game times animations by the
  clock: each step it compares the time since boot in sixtieths
  (`D_80099B34`) with three per step and moves animations on by the
  difference (`func_80027F48`, `D_8007782C`, `advance_animation_frame`).
  So the original's cutscenes run ahead per step: the opening (boot,
  from frame 1100; 52 at 1400-1500), Pirate Treasure Hunt's intro
  (pirate, 1500), Babies Win! and the closing scene (win, 2700-3800).
  `ref_set=Core[CountPerOp]=1` (a faster emulated CPU) changes nothing:
  it is the clock, not lost steps. Mupen64Plus has no setting for the
  retrace's length. A test
  option that runs the port's `osGetTime` that much faster in Dolphin
  would line them up (not done: it is the shared test harness).
- Its frames sometimes wait for the graphics (two frames still being
  drawn): a step then takes four retraces (26 extra by step 1900, 28 by 2600; the port none). The
  game's second random number generator (`func_8003A840`, state at
  0x800C3FA0) moves on once per message the main loop gets, so its
  values differ between the runs from the first second, and with them
  the computer players' routes and what a search finds. It also places
  Reptar Rally's wandering figure (`D_800581D0`, `func_8000D970`; square
  12 in the original's run, 20 in the port's, right in Tommy's way), so
  `reptar` and `zone` set it on both sides. Poking the state
  before a computer turn does not help: one extra retrace inside the turn
  is enough (tried in `pirate`). The spinner's own generator
  (`func_80047C20`) is called only by the spinner and matches.

Status (2026-12-12): plays. Through the menus (New Game, the game type,
the board size, the characters) into the board game: the intro cutscene,
the rules screen, the Spin menu, the spin and the move, then Tommy turned
and walked about the board with the stick. `tests/play.txt` passes (43
shots to frame 3250, log clean, median difference 2.5, worst 9.8).
Fixed for it:
- Menu icons grey: `N64RT_TLUT_ANY_FORMAT` (as the Elmo games; standard in
  the runtime since 2026-12-25), the
  game loads palettes with the tile's own format.
- Menu labels, character names, board messages and the credits missing:
  269 words in the data tables (0x80052AC0..0x80054Axx) point at strings
  in the rodata below 0x80003400, which on the Wii is the exception
  vectors and libogc's globals. `rugrats_entry` points them into the copy
  (`rugrats_lowimage`). The ROM has no other words of that form there (a
  code word 0x8000xxxx would be `lb $zero` with base $zero).
- `sprintf` and the two printf channels (varargs): `<stdarg.h>` found
  ultralib's MIPS one first; `__builtin_va_*` directly. The `%c` case reads
  an `int`.
- Floats passed as integer bits where a declaration disagrees with the
  definition: `gen_float_wrappers.py --extra` in the Makefile, as the Elmo
  games (four wrappers). Their other tools, `cast_calls.py` and
  `sp_frame.py`, find nothing in this decomp.
- `func_8000BDFC` and `func_8000C034` (the draw-node inserts) take a Vec3f
  by value: on MIPS three words in registers, on the PowerPC a pointer to
  a copy. The callers' `extern`s said otherwise: the matrices were float
  bits used as addresses (walls white, floor black, the Spin menu's icons
  missing). Both take three floats on the Wii; `func_8002C714`'s packed
  s16 pair likewise.
- 21 calls that left out arguments the N64 still had in a0/a1 (found from
  each call site in the ROM): camera track steps (`func_8001E28C`), text
  width for centred text, resource and object lookups, and others
  (decomp-wii.patch).
- Two "normalized" units with the wrong test. The decomp's build rewrites
  some compiled units' assembly to match the ROM
  (`tools/normalize_sn_schedule.py`, `normalize_kmc_schedule.py`: 645
  rewrites in 235 functions); two of them flip a branch (`beq` to `bne`)
  without the C saying so. `func_8001D91C` dimmed the rules screen only
  when it should not (undimmed, with the HUD over it), `func_800327A0`
  stored a room choice in the other case. The rewrites that change a
  branch's sense, a constant or a load's offset were listed
  (`normalize_audit.py` here: 236 of the 645; rerun it after updating the
  decomp) and the branch flips and most of the rest read against the ROM:
  the others are layout and register choices with the same result.
- The spinner (the stick with the ring and the number card) missing while
  it spins: the game draws the board, then clears the depth buffer (the
  colour image pointed at it and a fill of 0xfffc) and draws the spinner
  with a second camera. The runtime dropped every fill of the depth buffer
  (the platform clears it at the end of each frame), so the spinner lay
  behind the board's walls. Runtime: such a clear after something wrote
  depth in the frame is drawn now, depth only (`PLAT_ZFAR`, gfx_f3dex2.c
  `depth_clear`, gfx_gx.c); one before anything is drawn still costs
  nothing.
- The spinner's random numbers (`func_80047C20`) keep their seed in the
  N64's own word (0x80056010) on the Wii too, so a test can peek it in
  both runs; it matched.

Test alignment: the original's run sees each press one game step later
than the port (the pad state at `D_80058B58` changes at 762, 962 and 1702
for presses at 760, 960 and 1700; the port's at 761, 961, 1701). The two
sides count frames differently (the emulator a frame per controller poll
in which the clock changed, the port the clock itself), so what follows a
press runs a step ahead in the port: fast motion right after a press
differs (the camera pulling back after the spin, frames 1830-1845, 20-28).
A per-game input offset in the tools would line them up.

Open:
- The opening cutscene's drift: the reference emulator's clock (above).
- Not compared yet: a game with Hidden Squares on,
  two human players on the board (only in the mini-game), the volume
  sliders' effect, a whole game played to its end without pokes. Not run
  yet: anything on the Wii (wii/HARDWARE-TESTS.md).

Status (2026-12-11): boots through the logos, the title and the opening
cutscene in Dolphin, with speech; `tests/boot.txt` passes (log clean,
median difference 5.5). Fixed that day:
- Graphics microcode: F3DEX 1.23 at `D_800368C0` (`rugrats.ld`); without
  it the lists were read as F3DEX2 (unhandled 0xBC..0xB4 commands).
- Test clock `tick_addr=80099b30`, the main loop's step count (20 a
  second). The retrace count counted differently in the port (retraces)
  and in the original (game steps: the emulator counts a frame per
  controller poll in which the clock changed).
- The logos and text are drawn 512 wide: the game sets libultra's LPN1 and
  then edits it (width 0x200, xScale 0x333). `N64RT_VI_SIZE_LIVE` rereads
  the mode at every swap; the runtime had shown the left 320 columns.
- `osClockRate` (`D_80056040`) is scaled by 3/4 at boot, as libultra's
  osInitialize does: the main loop's step time ran at 3/4 speed, and the
  opening's lines of speech started early, over each other.
- Speech: `mix_stream_channels` (audio microcode commands on the N64) is
  native code in `rugrats_stubs.c`, mixing straight into the frame's
  output.
- `unpin.py` dropped `__asm__("" : "=r"(q) : "0"(p))`, which is `q = p`:
  the display-list macro's pointer and select_scene_texture_tiles' scene
  were left unset (stores to address 0). Such barriers are kept now.
- check_table_entry_ce08 calls func_8000CDC8() with no arguments (the N64
  had them still in a0/a1): passed explicitly (decomp-wii.patch).
Open (explained 2026-12-12, above: the reference emulator's clock): the
opening cutscene drifts behind the original from frame 1100
(Grandpa lowers the book later; by frame 1500 about 100 steps behind).
Speech lines last as long as their audio (plus the ring's delay), and the
game makes 21,770 samples a second of its 22,000, so the cause is
elsewhere. Not checked yet: the GSM decoder against the original's sound
(the speech is about as loud as the original's), the menus, the game.

Status (2026-12-07): links. The build (Makefile, from Nagano's and
BattleTanx's) maps `src/runtime` and the n_audio units in `src/game` to the
runtime (`libultra-replaced.txt`: names by machine code,
`wii/tools/libultra_names.py`, and by reading the units), takes the program
from the ROM at its N64 addresses (the game's C defines no data; rodata
below 0x80003400 comes from a copy, `rugrats_lowimage`), and has C for the
text emitter (`emit_textured_rectangle`, in `rugrats_stubs.c`). Audio: the
runtime's mixer in its classic mode (the game runs its own audio thread),
with n_alAudioFrame and n_alInit wrapped. The GSM speech decoder's
three assembly loops are in C too (`rugrats_stubs.c`, from the
disassembly; not checked against the original yet). Still to do: the speech
mixing into the audio command list (`func_8004381C`: the runtime runs no
audio microcode), and a test clock (`tick_addr`).

First boot in Dolphin (tests/boot.txt, port only): the image loads, the
video mode, controllers and synthesizer (22 kHz) come up, and the game
reads 94 KB from the ROM in its first second. Then `func_8001F588`
(select_scene_texture_tiles) takes a null scene: `func_80013238`
(load_resource_record) returned 0 for scene 0, so either the resource
table at 0x80058C38 (filled by `func_80012FB0`) is empty then or the
allocator (`func_8001A2B0`) failed. Its display lists then run past their
ends (4,000,000 commands). Next: log the table's count and the allocator's
result at that call.

The GSM loops (translated 2026-12-07): the decomp has the RPE decoding and
the long-term filter as assembly units, and the short-term filter's sample
loop (0x80045890..0x80045A54, after the gain table at 0x80045888) as no unit
at all (disassembled from the ROM). All three are GSM 06.10's reference
decoder without saturation (plain 32-bit adds, results stored as 16 bits),
with the state's history at offset 0 (dp, 160 entries), the filter's
registers u[8] at 0x140, the LAR state at 0x164..0x188 and the lag at
0x166.

Status (2026-12-05): intake only. The ROM is in the repository's root
(supplied 2026-12-07, SHA-1 checked: fb2a62f16256...), git-ignored. Every C file
outside its runtime compiles with devkitPPC, with `decomp-wii.patch`
(below).

## Intake (PORTING.md, step 0)

| Question | Answer |
|---|---|
| Complete? | Yes: 1,270/1,270 functions, all 32,216 bytes of initialized data. 29 asm functions remain by design (docs/ASSEMBLY_AUDIT.md). The runtime replaces most of them: boot, exceptions, libultra, 64-bit division. Three are the game's own: two display-list emitters with a custom calling convention (`emit_textured_rectangle_8001fa40.S`, `emit_scaled_textured_rectangle_8001f850.S`) and the GSM speech decoder's inner loops (five `gsm_*.S` in `src/runtime`). Those need C |
| Matches? | One unit per function, n64-decomp-kit as BattleTanx: KMC GCC 2.7.2, SN GCC and IDO units, many "normalized". No linked ELF |
| Graphics microcode | F3DEX 1.23: the runtime's F3DEX 1.x |
| OS layer | libultra, but much of it under descriptive names in `src/runtime` (193 files: `create_thread`, `send_message`, `set_vi_mode`, `start_pi_dma`, the scheduler, the matrix maths). Each must be mapped to the runtime's libultra function, or kept where it is game logic (the scheduler, `gsm_*`, the formatting code). `src/libultra` has the rest under libultra's own names |
| Audio | n_audio (`n_al*`) with the libmus music player (`src/libmus`): `audio_naudio.c`, as Harvest Moon. GSM-compressed speech, decoded on the CPU |
| Overlays | None: one program, 0x80000400..0x80057280, BSS to 0x800C7E30 |
| Saves | Controller Pak checks (`osPfsIsPlug`, controller CRCs); whether it saves anything is to be seen |
| Region | USA |

## The build, from BattleTanx

The same plan as BattleTanx (`wii/bt1/NOTES.md`): a same-address image for
the data and BSS, and globals by address. As with Nagano, the program
starts at 0x80000400, under the Wii's exception vectors and libogc's
globals (0x80000000..0x80003400). Function pointers to code there need a
table instead of a branch written at the address. `src/runtime` holds most
of the code below 0x80005000, and the runtime replaces most of it.

## MIPS assembly in the game's files (2026-12-05)

The 1,049 C files in `src/game`, `src/data`, `src/libmus` and
`src/libultra` compile with `powerpc-eabi-gcc -O2` (BattleTanx's flags).
Each file goes through `wii/tools/unpin.py` first: 69 files pin variables
to MIPS registers (`register T x __asm__("$17")`) or use empty asm barriers,
which mean nothing on the Wii. `decomp-wii.patch` replaces the real MIPS
asm in eight game files:
- `lw base, -0x7E10(base)` (the grid record functions): a C load.
- `addu` (parser_set_position): `+=`.
- `sqrt.s` (square_root): `__builtin_sqrtf`.
- `sll %0,$30,1` (render_minigame_players): `angle_base << 1` ($30 is
  angle_base). Its `mtc1 $0,$f20` is dropped, since the next line sets
  `zero` anyway.
- `func_8003AF30` (return_command_token): returns its first argument.
- `func_80011558` (jump_to_state_handler): a branch into the middle of
  func_80014084 that nothing references. Not built.

## 8 and 16-bit results and arguments (2026-12-27)

A function that gives a `u8` or `s16` leaves the rest of the register as it
is: its compiler (a GCC) let the caller cut the result down, by the caller's own
declaration, and the function its own narrow parameters. GCC on the Wii relies
on the other side having done it, and where a file declares a function
otherwise than its definition nobody does. 19 such results and 86 arguments
in the source here; `narrow.mk` (`wii/tools/narrow_calls.py`) cuts each at the
call while the game is built. None is known to have shown.

## Where the decomp's C is not the game's (2026-12-27)

The decomp marks these as matching, but the shadow check with made-up calls
(PORTING.md, step 3) found the original doing something else. Fixed under
`TARGET_WII`:

- `func_8001BDD0`: the original calls `func_8001DEF8` in both cases of its
  test, the C in one. Without the call `D_80052F10` stays set and
  `func_8001D130` and `func_8002D4C0` go on drawing markers.
- `func_80009194` (`find_record_state.c`): the comparison is unsigned, so only
  0x17C to 0x17F count as state 2. `func_800219EC`, the computer players'
  choice of a room to head for, asks it.
- `func_80020E8C`: with `D_80052F18` at 2 (the Reptar board) every figure is
  solid; the C went on to the test that fades those in the way of the camera.
- `func_80026824`: in Reptar Rally with the view in a baby's zone the original
  draws the figures, calls `func_80027880` (markers on a run of the ring's
  squares, when one is set in `D_800581C0`) and is done. The C went on to
  draw a room, from a room table that board does not load: reads at address
  0x264C, and no markers.
- `func_8001906C`: the list of connected controllers moves on only for a
  controller that is there. It mattered with a gap between them (ports 1
  and 3): the main menu's list had an empty place.

And one of the port's own: `update_main_menu_800191ec` read `D_800530CE`, the
low half of `D_800530CC`, before the whole was written (two names of one
variable). With 60 made-up calls each, 940 of the 998 functions the original
keeps in memory got through, 60% and more of their code. The 7 that still
differ do so on values the game never has, or in the last bit of a double
(KMC GCC's own 64-bit integer to double conversion cuts off, GCC's rounds:
the sine and cosine tables' helpers).
