# Pilotwings 64 (USA): intake

Answers to PORTING.md step 0, from the decompilation
[n64decomp/pw64](https://github.com/n64decomp/pw64) at commit
`72ba33bd6b008cdd13c7e02e6aba5862ffb91867` (2026-11-10). Not released on the
Wii Virtual Console.

| Question | Answer | In scope? |
|---|---|---|
| Is the decomp complete? | Yes: 100% matching, no `INCLUDE_ASM`. Handwritten assembly left: the MIO0 decompressor and two COP0 helpers (`asm/kernel/decompress_mio0.s`) and one 16-byte data table. | Yes: `kernel_asm.c` is their C version |
| Does it match? | Yes: `build/pilotwings64.us.z64: OK` (ROM sha1 `ec771aedf54ee1b214c25404fb4ec51cfd43191a`). | Yes |
| Compiler | IDO 5.3 (`make -C tools`). | - |
| Graphics microcode | **Fast3D** (`gspFast3DTextStart`; the F3DEX set-up is overwritten). Display lists in the Fast3D format. | Yes, with work: the runtime's F3DEX 1 translator handles Fast3D's vertex loads and triangles too (`N64RT_UCODE_FAST3D`) |
| OS layer | Plain libultra with the game's own scheduler (`kernel/sched.c`). | Yes (`shim_libultra.c`) |
| Audio | libultra's compact sequence player and sound player (`alCSPNew`, `alSndpNew`) on the classic synthesizer. | Yes: the player sources are built from the decomp; the runtime gained `alSynStartVoiceParams`, `alSynSetPriority` |
| Overlays | None: entry, kernel and app segments at 0x80200050-0x80381470; the rest of the ROM is a file system. | Yes: `N64_FIXED_RANGES` 80200050-80381470 |
| Saves | EEPROM. | Yes |
| Region | US. | Yes |

## Decomp patch

- `system.c`: the app segment is not copied out of the ROM (it is built in).
- `audio_manager.c`: the reverb's numbers are in an array inside an `if` and
  read after it ends; it is `static` here (GCC never wrote them: until
  2026-12-29 a stand-in reverb was heard).
- `audio_manager.c`: the audio heap is a buffer of its own. The N64 version
  uses 0x80000400-0x800417DC and clears it at start-up; on the Wii the start
  of that range is the system's exception vectors and OS data (the first
  boot jumped to address 0x400).
- `uv_dobj.h`: an object's part transform indexes (`unk2`) and a pose's
  entries (`unk0`) get their real sizes. Declared `[1]`, GCC compiled
  `uvDobjModel`'s slot search so it always failed: no object with more than
  one part was ever drawn (the aircraft, the title logo).
- `uv_graphics.h`: `unk328` gets its real size (6), filled in a loop.
- `system.c`: `_uvDebugPrintf` goes to the runtime (`n64rt_game_vlog`), so
  test builds log the game's warnings as `game: ...`.

## Runtime additions

- Fast3D display lists; `osPiRawReadIo`/`osPiReadIo` (the game looks for a
  development cartridge's marker past the end of the ROM); `osMemSize` is
  defined (4 MB) instead of resolving to its N64 address in the Wii's
  system area; the scissor is clipped to the viewport for triangles, as the
  RSP clips to the view.
- Texture memory: a tile is capped at the rows actually loaded (the menu
  font is one 432x128 tile); LoadBlock with dxt 0 leaves odd rows swapped
  (the copyright line and character sprites).
- Texture rectangles have a shade colour of zero, as on the RDP (the screen
  border, combined from SHADE, was white).
- Filtered texture rectangles sample where the RDP does (each pixel's
  top-left corner, not half a texel further): the text had the next row of
  the font sheet as dotted lines under it (seen on the Wii, 2026-11-30).
- Shadows (`src/app/shadow.c`, `MODEL_HG_SHADOW_COLUMN` and the like): the
  game points the colour image at the depth buffer, draws a column's back
  faces into it as colour 0 (nearest depth), then draws the front faces,
  which pass only where the column goes through the ground. The runtime
  marks those pixels in the frame buffer's alpha instead and draws the front
  faces only where unmarked (`PLAT_ZMARK`, gfx_gx.c). Before, the first pass
  went to the screen: a large black shape under the glider.

## Status

Boots; intro flight, aircraft, title logo, title screen and menu text right
in Dolphin, log clean (`attract`). The intro is timed by the game's clock,
so the port's frames are a little behind the original's at the same frame
number (it draws more frames per second); the difference at frames 700-1100
is that, not drawing.

Next: the game modes (`state=` lines, a test per mode).

## Holes in walls seen from very close (fixed 2026-12-24)

The game's microcode does not clip at the near plane: what lies between the
eye and that plane is still drawn, at the nearest depth. The runtime cut it
off, which left holes in walls seen from very close. Built with
`-DN64RT_UCODE_NON` it draws that part too (`at_near` in gfx_f3dex2.c and
gfx_gx.c). The four tests pass with it.

## Two variables read before they are set (fixed 2026-12-27)

The port starts such variables at zero; the N64 has whatever its stack held.
Both came out of the shadow check (PORTING.md, step 3):

- `uvGfxStateDraw`: with the drawing state unchanged since the last call, the
  code that sets the colour mode of see-through surfaces in fog reads a
  texture number it only sets when the state changes. The N64 finds the last
  call's; zero meant "textured", so an untextured surface drawn twice in a row
  was coloured by whatever texture was loaded.
- `envSound_802E2A00`: compares each sound of a level with a number set on
  Crescent Island only. Zero is a number those sounds have: on every other
  level nearly all of them (187 of 210 in the class B rocket belt test) got a
  new random volume and pitch each frame, and used up random numbers the
  game's other parts then lacked.

After that, 399 functions compared on that test's dumps, none differ.

## The function check (2026-12-27; PORTING.md, step 3)

All tests' dumps: 658 functions run beside the original's in real frames, 3
different, all harmless: `menuCreateItems` and `snowUpdate` store the address
of one of the port's own functions, `uvGfxStateDraw` is skipped (reason in
`shadow.conf`). 1,518 with made-up arguments, 59 different, each looked at:
values the game never has.
