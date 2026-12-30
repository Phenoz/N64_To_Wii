# Tony Hawk's Pro Skater: porting notes

Decomp: github.com/andrewnakas/thps64, commit 82558fd (2026-10-24), CC0
(its `port/` also has MIT code from the Pilotwings 64 recomp, which the Wii
build does not use). Version: US V1.1 (`NTFE`), SHA-1
4900b6c92fb8df1765e91e891dccc525bb102fe1, 12 MiB. It was never on the Wii's
Virtual Console. The decomp is cloned to `thps-decomp/` (git-ignored).

Status (2026-12-05): in Dolphin it boots through the Expansion Pak and
Controller Pak notices, the logos and the attract demo, and goes through
the menus into Free Skate in the warehouse, matching the original
(`tests/README.md`: `boot`, `demo`, `menus`, `freeskate`). Not tried on a
Wii.

## Is it complete enough?

Yes, for a port. 2,511 of its 2,512 functions are C:
- 2,449 match the original byte for byte (`src/funcs/`).
- 62 do not match, but have C that does the same thing (`src/nonmatching/`).
  Each was checked block by block against the original assembly. The
  decomp's own "playable decompiled build" runs all 62 from C, and in
  Mupen its screenshots match the original's from boot through the title
  and the attract demo. Gameplay with input was not covered. Each file's
  `NON_MATCHING:` note says what differs. Usually it's only register
  allocation; a few are a switch laid out differently.
- The one function without C is libgcc's `__udivdi3`, which the Wii's
  libgcc provides.

The 62 are where a port bug is most likely. If something misbehaves, check
them first: `tools/nm_bisect.py` in the decomp finds which one.

## Intake (PORTING.md, step 0)

| Question | Answer |
|---|---|
| Graphics microcode | F3DEX2 (`gspF3DEX2_NoN_fifo`, and `_xbus`): the runtime's main one |
| OS layer | libultra in the boot segment (0x80000400..0x80012F10, built with IDO, not decompiled: it is Nintendo's library). The game calls 75 functions there. 72 are named libultra, libc and libaudio functions (`config/n64sym_boot.txt`): the runtime has them. Three are unnamed: `func_80000B08(dst?, src, size)`, probably the ERZ unpacker; `func_8000C140(buf)`, a Controller Pak call made before `osPfsInitPak`; `func_8001062C(char *, void *)`. Identify them from the ROM's assembly |
| Audio | n_audio (`n_aspMain`) with libmus (`alHeapInit`, `_doModFunc`): `audio_naudio.c`, as Harvest Moon |
| Compression | Nearly the whole ROM is in "ERZ" blocks, Edge of Reality's renamed RNC ProPack (methods 1 and 2). The game code itself is 14 ERZ chunks the boot unpacks to 0x80016AC0. The Wii needs a C RNC unpacker: Turok 2's decomp has one (`port/assets/rnc.c`, CC0) |
| Overlays | None: one game image, 0x80016AC0 + 0xDF9A0 (rodata, then text 0x800223C0..0x800C0E1C, then data), BSS to 0x800FC8C5 |
| Memory | Uses the Expansion Pak (8 MB) if present ("Expansion Pak found"); runs in 4 MB too |
| Saves | Controller Pak (`osPfs*`) and the Rumble Pak (`osMotor*`): contpak.c with libultra's pak code |
| Language | C, plus 17 files of C++ (`/* compiler: cc1plus */`): constructors only, no compiler vtables. The game's own vtables (GCC 2.x layout: delta, index, function) are written out in C and live in its data |
| Region | US V1.1 |

## The build: as BattleTanx

Each function is its own file, named by address, and globals are named by
address too (`D_800DC950`). There is no linked ELF. So it gets the
BattleTanx plan (`wii/bt1/NOTES.md`): a same-address image.
`tools/build_main.py` in the decomp rebuilds the game image (`main.bin`)
from the ROM. Load it at 0x80016AC0, which is above the Wii's exception
vectors and libogc's globals, and put each `D_8XXXXXXX` at its address.
Function pointers in data and the vtables point at N64 code addresses: write
a branch to the Wii function at each function's address
(`config/functions.csv` lists all 2,512).

## Compile check (2026-12-05)

All 2,511 files compile with `powerpc-eabi-gcc -O2 -std=gnu89` (C) or
`powerpc-eabi-g++ -fpermissive` (the 17 C++ files), each through
`wii/tools/unpin.py`. unpin.py now also drops MIPS `.set noreorder`
directives (7 files). `decomp-wii.patch` handles two non-matching
functions that keep PlayStation leftovers:
- func_8005D0B0 reads GTE registers (`mfc2 $25..$27`) and func_8006F574
  writes them (`ctc2 $5..$7`). The N64 has no GTE, so on the VR4300 these
  only reach the COP2 latch. The Wii keeps a variable for it,
  `thps_cop2_latch`, to be defined in `wii/thps/thps_stubs.c`.
- func_8006F574 also reads its caller's `$fp` register, which stands in
  for a screen position the PlayStation code computed and the N64 code
  never sets (3D text entries). The patch reads `thps_caller_fp`. **Open:**
  find in the ROM's assembly what its callers leave in `$fp`, and set
  `thps_caller_fp` to that. Text drawn in 3D will be misplaced until then.

## The port (2026-12-05)

Built as BattleTanx (`wii/bt1/NOTES.md`): the Makefile compiles every decomp
file, `gen_syms.py` places each `D_8XXXXXXX` at its address and writes the
branch table, and `thps_stubs.c` stands in for the boot segment:
- `thps_entry` unpacks the 14 ERZ chunks of the game image from the ROM
  (table at 0x13B14) to 0x80016AC0 with `rnc.c` (Turok 2's decomp, CC0,
  which also takes the `ERZ` tag), writes a branch at each N64 function
  address, and calls the game's entry, `func_800C0480`. The decomp has no
  C for that one (it sits after `func_800C03CC` in `functions.csv`); it is
  written from the ROM's code.
- The three unnamed boot functions: 0x80000B08 is the ERZ unpacker
  (`thps_unpack`), 0x8000C140 the old `osPfsRepairId`, 0x8001062C an empty
  debug print. libultra's sprintf (0x800057E4) is `thps_sprintf`.
- `func_8006F574`, the PlayStation text routine that reads its caller's
  `$fp` (above), is never called: no call, pointer or address of it exists
  in the game, so `thps_caller_fp` is never read.

Bugs found so far, all fixed in `decomp-wii.patch` (under `TARGET_WII`)
unless said otherwise:
- **Matrices finished by the next local.** The level's piece matrices
  (`func_80037DC8`) are declared `f32 mtx[4][3]`; the translation row is
  `copy`, the next local on the original's stack (`copy = pos`). On the Wii
  the row came from the scale vector instead, every piece was moved to
  (1/16, 1/16, 1/16), and the attract demo showed the skater on a grey
  background (1,431 of 2,014 triangles off screen). `func_80034C44` does
  the same with `f32 m[12]` and `pos`. Both get a whole 4 x 4 matrix with
  the row written in. Two 15-float frame structs (`func_80025430`,
  `func_80027644`) get the 16th float the identity function writes.
  `func_8003460C`, which places the level's objects (the sawhorse, the
  plank and sawdust patches, the boxes), does it with `u8 mtx[0x30]` and
  `save`: in free skate they were drawn at the origin, or not at all.
- **Rotation angles passed as integer bits.** `func_80023058` builds an
  object's rotation from three angles; it declares the rotation functions
  `(void *, s32)` and passes each angle's bits. MIPS passes a float that
  follows a pointer in an integer register, so that worked; the PowerPC
  reads the angle from a float register, which held something else, and the
  objects spun about tilted axes (a crate stack became one large tilted
  crate beside the skater). `gen_float_wrappers.py` missed these: the
  rotation functions return a pointer to an array, `f32 (*f(...))[4]`,
  which its parser did not read, so they had no definition and no wrapper.
  It reads that form now (four more wrappers, `func_80023058`,
  `func_800240A0`, `func_80037300`; BattleTanx: Global Assault's are
  unchanged), and so does static_checks' `param-type`.
- **Arguments walked from the stack.** `func_8009BD70` and `func_800AA5E4`
  read their variable arguments with a pointer past the last named one, as
  the MIPS stack lays them out; they use `<stdarg.h>` on the Wii. The first
  passed sprintf a number as its format. So did the main menu builder
  `func_8003C1A4` (text and value pairs after the count): the menu had one
  item of garbage text instead of six. And three sound functions,
  `func_800AA1E8`, `func_800AA354` and `func_800AA4A0`, with a home-made
  `va_start` (sound ids picked from the caller's frame). `static_checks.py`
  now reports these (`stack-varargs`).
- **A local returned by address.** The skater update functions
  (`func_800543F8`, `func_80052828`) have an inline helper that returns
  `&r`, its own local, and the caller copies from it. On the N64 the value
  was still on the stack; GCC returns a null pointer, and the port crashed
  as the level started (invalid reads at 0, 4, 8). The local is static on
  the Wii. `static_checks.py` reports these (`local-addr`).
- **ultralib's `<stdarg.h>` in the stubs.** `thps_stubs.c` is compiled with
  ultralib's headers, whose `<stdarg.h>` is the MIPS one (a `char *` list);
  newlib's `vsprintf` then read its argument list from the arguments
  themselves (invalid reads at 0xA, the SFX level, and at 0x43300000).
  `thps_sprintf` uses the compiler's `__builtin_va_list` (thps_stubs.c).
- **Arguments left in registers** (static_checks `arg-count`, 70 calls).
  Most are C++ constructors calling a base constructor with `this` still in
  a0, or wrappers passing their own arguments on. On the Wii that works only
  while GCC happens not to reuse the register. Each call now passes them;
  callers that did not declare the parameters they pass on gained them.
  Two passed real values the decomp dropped: `func_80024BC4` copies the
  matrix its caller gives in a1 (it copied from a null pointer), and
  `func_800543F8` passes the bonus to `func_800696B0` (which keeps it as a
  best score). `func_80042168` is sprintf returning its buffer; it is a
  variadic function on the Wii. `func_80062EBC`'s callers leave junk in
  a0-a2 and nothing reads them: it passes zeros. `checks-reviewed.txt` has
  the rest (struct returns, which both CPUs pass the same way).
- **More of them, through `f()` declarations** (33 calls). The check now
  counts the arguments of calls through unprototyped declarations too.
  `func_800A9958`, which starts a sound, called `func_800A9D64()` with
  nothing: sounds checked a table at address 1 once a level ran (58
  invalid reads). `func_80082AC4` passes zeros to `func_80062A90`, as
  `func_80062EBC` does.
- **Declarations with more parameters than the definition.**
  `func_800A85C8` takes 15; its six callers declare 16, with floats where it
  takes integer bits. `gen_float_wrappers.py --extra` now wraps these too.
- **Runtime: a TMEM load dropped whole when a later one overlapped it.**
  The spray off the board in the wet corner loads 1 KB at TMEM word 0 for
  a texture that uses the first half, then a second texture at word 0x40,
  and draws with both. The runtime dropped the first load as soon as the
  second overlapped it, the draw lost its texture and came out as a white
  quad on the floor. A load now cuts short an earlier one that starts
  below it, as TMEM keeps those words (`gfx_f3dex2.c`, `cmd_load`).
- **Constructors.** g++ gives a constructor no assembler name, so
  `func_8007CD00` calls the one at 0x8007C68C by hand.
- **Structs by value.** `func_800A3750` takes a struct by value, which
  MIPS passes in argument slots and the PowerPC by address; the Wii build
  takes the words separately.

## Two players (2026-12-19)

Split screen drew both 3D views black: the cameras' projection was junk.
`func_80027FF4` reads each player's field of view from a table of floats
(`D_800F6560`, written by `func_800279A8`) through a struct that calls them
`s32`, and passes them to `func_800A4350`, which takes floats. On MIPS the
bits arrive either way; on the PowerPC the integers went to integer
registers and the function read the near and far planes as its angles.
`gen_float_wrappers.py` makes the wrapper for it now: it had not read the
17 C++ files (the Makefile left them out, and the pattern did not take
`extern "C"`), and `func_800A4350` is one of them. `static_checks.py` reads
`extern "C"` too now.

## The level objects' scripts (2026-12-27)

The things that move in a level run scripts of 16-bit words. `func_8007241C`
runs them: a word below 0x1000 goes to the object's own command handler
through its vtable (entries 8 and 9), and the
handler (`func_80070CE0` and the like) takes the word as its second argument.
The decomp's C called it with the object only; its comment calls the
`andi a1,v1,0xffff` in front of each call an unexplained extra instruction.
On the Wii the handler ran the command that r4 happened to hold: in Roswell
word 0x429B with argument 1000 became command 0x42B4, which looked up object
1000 of 324 and read from address 0 (the log's "invalid read", the first sign
of it), and in every level the objects did something else than in the
original. Under `TARGET_WII` both calls pass the word. The levels match the
original better since: Roswell 25.5/75.9 before, 4.9/13.9 now.

Found because Dolphin's log had the two reads; `wii/tools/ptrcall_check.py`
now looks for calls through pointers that leave an argument out. Its other
candidates here are harmless: none of the functions in those vtable slots
reads a second argument.

## Twice the texture (2026-12-27)

Most surfaces are drawn with `TEXEL0 * SHADE`, then `TEXEL1 * SHADE + COMBINED`.
In the second cycle TEXEL1 is the next pixel's TEXEL0, so this is the texture
once more, twice as bright. The runtime drew that right but also looked for a
second texture in the next tile ("TEXEL1 tile 2 not found" in the log) and gave
it a texture stage when it found one. It no longer does.

## 8 and 16-bit results and arguments (2026-12-27)

A function that gives a `u8` or `s16` leaves the rest of the register as it
is: its compiler (a GCC) let the caller cut the result down, by the caller's own
declaration, and the function its own narrow parameters. GCC on the Wii relies
on the other side having done it, and where a file declares a function
otherwise than its definition nobody does. 13 such results and 350 arguments
in the source here; `narrow.mk` (`wii/tools/narrow_calls.py`) cuts each at the
call while the game is built. None is known to have shown.

Also: `func_800964F8` is empty, and `func_80091974` hands its result on as the
next menu state: 13, which the N64 finds in the register because the branch
before had put it there. On the Wii the state was whatever r3 held, for a
skater whose profile has its `unkC` set. Written out under `TARGET_WII`.

## The skater's shadow (fixed 2026-12-30)

The game squashes the skater's model onto the ground and draws it at one fixed
depth (primitive depth 0, the nearest), so that where it lies over itself only
the first layer counts. Then a clear sheet over the same ground writes the
ground's own depth back, with no depth test, and the skater is drawn. The sheet
did nothing on the Wii (GX writes no depth with the test off), and since the
runtime takes primitive depth seriously (2026-12-27) the shoes and the board
were behind the shadow while rolling, in every video mode; the tests passed,
as it is a spot of 30 pixels. Now as the original, on the Wii too.

## The function check (2026-12-27; PORTING.md, step 3)

385 functions run beside the original's in frames of the tests, none
different; 2,258 with made-up arguments, 9 different, each looked at: values
the game never has.

## Next

1. The strict pass on more tests, then the Wii (`wii/HARDWARE-TESTS.md`).

Career mode (goals, tapes, saving to the Controller Pak and loading) matches
the original since 2026-12-18 (`career-save`, `career-goal`); nothing
needed fixing. The score is the word 0xA20 into the skater object, whose
address is in 0x800D61A8.
