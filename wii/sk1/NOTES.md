# Snowboard Kids (USA): intake

Answers to PORTING.md step 0, from the decompilation
[cdlewis/snowboardkids-decomp](https://github.com/cdlewis/snowboardkids-decomp)
at commit `4422af6802b8120b9df5969943689fc694cecc57` (2026-10-31). Same decomp
author as Snowboard Kids 2, and the engine is the same family (the task
scheduler, `gFrameCounter`, relocatable heap, libmus), so `wii/sk2/` is the
starting point.

| Question | Answer | In scope? |
|---|---|---|
| Is the decomp complete? | Yes. `grep -rn INCLUDE_ASM src/` finds nothing: all 210 C files are C. The 20 `.s` files are the boot entry point, libultra's hand-written OS routines (`ultra/os/*`, `bzero`, `bcopy`) and the RSP microcode blobs, none of which the port builds (the runtime replaces libultra). | Yes |
| Does it match? | Yes: `build/snowboardkids.z64` must equal sha1 `1583bacc9046a360df8ea4d536942155247e154c`. | Yes |
| Compiler | IDO 5.3 (static recomp, `make -C tools`), not KMC GCC as in Snowboard Kids 2. Only matters for the decomp's own build; the port compiles the C with devkitPPC. | - |
| Graphics microcode | **F3DLX** (`gspF3DLX_fifo`), Nintendo's F3DEX 1.x family (no near clipping), so the display lists use the **F3DEX 1 command format** (`-DF3DEX_GBI`), not F3DEX2. No S2DEX: sprites are texture rectangles. | Yes, with work: the runtime's interpreter reads F3DEX2 only. Added an F3DEX 1 front end to `wii/n64rt/gfx_f3dex2.c` that rewrites each command into its F3DEX2 form (different opcodes, vertex/matrix/moveword/movemem/othermode encodings, geometry mode bits). Selected per task by the microcode pointer, like S2DEX. |
| OS layer | Plain libultra 2.0I, the decomp's own copy in `src/ultra/` (threads, message queues, its own scheduler in `src/audio/scheduler.c` and `src/engine/system_runtime.c`). No NuSystem. | Yes (`shim_libultra.c`); `src/ultra/` is left out of the port except `gu/` |
| Audio | libmus (`src/libmus/`) on the classic synthesizer (`alSyn*`, `src/ultra/audio/`). | Yes (`audio_naudio.c`, classic API, as Snowboard Kids 2) |
| Overlays | None. One code segment, `main` (0x80000450, text/data to 0x800E29C0, bss to 0x80160480), then the `buffers` segment (bss, 0x80160480-0x803FF000). Everything else in the ROM is data loaded to segmented addresses (0x02000000...), not code. | Yes, and simpler than Snowboard Kids 2: `N64_FIXED_RANGES` covers everything, no overlay ranges to leave out |
| Saves | **Controller Pak only** (`osPfs*` in `menu/main_menu/controller_main_menu_flow.c`, race records and unlocks), plus Rumble Pak (`osMotor*`). No EEPROM/SRAM. | Yes: the port builds libultra's own Controller Pak code from the decomp over `n64rt/contpak.c`, which keeps a 32 KB pak image in controller 1 (`sd:/sk1/sk1.mpk`, an emulator's .mpk layout). The Rumble Pak reports as absent |
| Region | US (`snowboardkids.yaml`). The decomp also builds JP. | Yes |

## Port-specific values

- Test clock (`tick_addr`): `gFrameCounter` at 0x801235B0 (an `s16` in a
  4-byte slot; the 32-bit word changes once per game step, wraps at 0xFFF).
  Advanced in `engine/game_task_scheduler.c`, the same scheduler as
  Snowboard Kids 2.
- `N64_FIXED_RANGES`: 80000450-803ff000 (no overlays).

## Not in scope yet

- Rumble (the Rumble Pak reports as absent; a Wii Remote could rumble).
- A Controller Pak in controllers 2-4.

## Found while bringing it up

- The decomp's build needs clang (a few data files and one explicit-BSS file
  are compiled to MIPS assembly with it). `setup.sh` unpacks Ubuntu's clang 18
  into `toolchain/clang` when the system has none.
- Its data sizes in the N64 ELF come from `symbol_addrs.txt` annotations and
  are often short (text scripts, tables); `gen_layout.py` now measures each
  slot up to the next N64 symbol, which places 953 variables instead of 910.
- One variable has `__attribute__((section(".data")))`; the Makefile's `sed`
  strips `.data` as well as `.bss` markers.
- `initMenuAssetHandles` and `releaseMenuAssetHandles` loop from
  `gAssetHandles` until they reach `&gMenuAsciiFontPaletteIndex`, the next
  variable. GCC's points-to analysis decides those can never be equal and
  compiles endless loops that overwrite all memory, exception vectors
  included (boot froze with no log). The game is built with `-fno-tree-pta`;
  `static_checks.py` has an `endless-loop` check for it now.
- The game thread stops and restarts the audio thread (`osStopThread(&gAudioThread)`)
  as a lock around sound state; the runtime now stops other threads.
- F3DLX's no-op is 0xC0 (F3DEX2's is 0x00).
- Controller Pak: `contpak.c` formats a missing image exactly as libultra
  writes it (its start-up rewrites of the ID and inode blocks leave every byte
  unchanged) and writes changes to the card half a second after the game
  stops writing. Tests get a pak only from a `pak` line in the script (the
  reference emulator then gets one too).
- Fog: a vertex behind the camera got full fog in the renderer (z / w is above
  1 there), so the translucent cliff walls next to the camera on Rookie
  Mountain came out the fog colour. It gets none now, as on the N64.
- Split screen came out black: right after swapping, the game starts the
  next frame (a black fill), and the runtime, which has one picture where the
  N64 has two framebuffers, copied the picture out only at the next retrace.
  The finished frame is now copied out when the next display task starts (or
  at the retrace if none does), without waiting: making the task wait for the
  retrace changed the game's pacing. In one player the next frame also always
  started first, so the old copy showed the start of the next frame.
- Test screenshots are dumped on the platform's own thread: dumping is slow,
  and on a game thread it would change the game's pacing.
- In split screen a frame is presented every other game step, so a test
  screenshot is taken with the first frame at or after its step, as the
  reference emulator does.
- Writes past a function's own variables (`wii/tools/bounds_check.sh sk1`,
  2026-12-26). `drawRaceUiPackedTime`, `drawCharacterSelectCourseRecordTime`
  and `drawRaceUiScoreAttackPointTotal` print into the 16 or 8 bytes in front
  of their buffer: free space on the N64, on the Wii the place where
  `sprintf` keeps its caller's registers, one of which came back changed.
  Nothing showed, because the compiler had a 16-bit number in it. The launch
  ramp (`updateRacePlayerMode07LaunchRampTakeoff`, `...Drift`) writes two and
  one words past its scratch array. All have the room now.

## Found by made-up calls (2026-12-27)

The shadow check's made-up calls (PORTING.md, step 3), 1,865 functions:

- The prize money, the rank prize and the target time after a race put their
  text together 8 or 12 bytes below their own buffer and read it there. The
  N64's frame had room; on the Wii `sprintf`'s own frame and the saved return
  address are there: the amounts were missing, with only their "G" on
  screen. Buffers of their own under `TARGET_WII`; the test `race-finish`
  shows them.
- `gRacePlayerHitEffectAngle` is the low half of `gRacePlayerHitAngle`, read
  in the function that writes it: one name now.
