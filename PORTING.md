# Porting an N64 game to the Wii

The procedure every game in this project goes through, from picking a
decompilation to a release people can build. Each step ends with a check that
says whether it is done. Most checks are scripts; where they are not, the
step says what to look at.

The steps are in order, but expect to loop: a test in step 4 often sends you
back to step 2 or 3.

## Rules that never bend

- Nothing from a game goes into this repository or anywhere public: no ROMs,
  no extracted assets, no built `.dol`/`.elf` (they contain the compiled
  game), no screenshots or recordings of the game in the repository. Test
  output goes to `wii/out/`, which git ignores.
- Players supply their own ROM; `setup.sh` checks its checksum and builds
  everything from it on their machine.
- Changes to a decompilation ship as a patch (`wii/<game>/decomp-wii.patch`)
  applied by `setup.sh`. Guard every change with `#ifdef TARGET_WII` so the
  decomp's own N64 build still matches the original byte for byte.
- Credit the decompilation project in the README and talk to its maintainers
  before announcing a port of their game.

## Status levels

| Level | Meaning |
|---|---|
| Boots | Reaches the title screen in Dolphin |
| Playable in Dolphin | Every mode in the coverage list is reached and matches the original (step 4) |
| Verified on Wii | The real-hardware checklist passes (step 6) |
| Released | Documented in the README, in `setup.sh`, packaged (step 7) |

## 0. Intake: can this game be ported?

Answer these before starting, in `wii/<game>/NOTES.md`:

| Question | How to tell | What we support |
|---|---|---|
| Is the decomp complete? | `grep -rn INCLUDE_ASM src/` finds nothing that is built | Only C: any function still in MIPS assembly must be decompiled first |
| Does it match? | The decomp's build verifies its checksum | Matching (non-matching works but behaves less predictably) |
| Graphics microcode | `grep -rn "gspF3D\|gspS2D\|gspTurbo" src/` | F3DEX2. S2DEX only partly (sprites/backgrounds). F3DEX 1.x, Fast3D, and Rare's F3DDKR (Diddy Kong Racing). Other custom microcodes (Factor 5's, Rare's later ones) need a decoder of their own: look for the decomp's documentation of its commands first |
| OS layer | NuSystem (`nuGfx*`, `nuAu*`) or plain libultra (`osCreateThread`, `osViSetMode`) | Both (`shim_nusys.c`, `shim_libultra.c`) |
| Audio | libmus/`n_audio`, or `alSyn*`/`alAudioFrame` | Both (`audio_naudio.c`) |
| Overlays | `powerpc-eabi-readelf -S -W <decomp>.elf`: RAM sections whose addresses overlap. Without an ELF: calls to `func_` addresses outside the program's text, and who calls `osInvalICache` (code loaded from ROM). A decomp's "100%" can cover the main program only (Nagano: 13 overlays in MIPS) | Yes, with care (step 3), once they are in C |
| Saves | EEPROM, SRAM, Flash, Controller Pak | EEPROM and SRAM. Controller Pak for libultra games: build libultra's own pak code (`contpfs.c`, `pfs*.c`) from the decomp with `n64rt/contpak.c` under it (Snowboard Kids). The Rumble Pak reports as absent |
| Region | | One version per game, US unless there is a reason |

Done when: the notes say what the game uses and nothing is out of scope.

## 1. The decomp builds from the player's ROM

Add the game to `setup.sh`: its ROM checksum, the decomp's repository at a
pinned commit, submodules, the original compiler (most decomps fetch their own),
and the commands that build it.

Done when: `./setup.sh <rom>` in a fresh copy of the repository builds the
decomp, and the decomp's checksum check passes. The Docker image (`Dockerfile`)
is the fresh copy to try it in: it finds what only worked because this machine
had it (a library fetched for another game, a tool unpacked by hand).

Keep the build the same on every machine: sort file lists with `LC_ALL=C sort`
(the shell's sort follows the language setting, and the link order with it),
sort `os.walk`/`glob` results in generators, and don't take "the first symbol"
from `nm -n` on an unlinked object (every function is at 0 there: `nm -p` keeps
the source's order). A game built in the image and here should be identical.

## 2. The Wii build

Start `wii/<game>/` from the closest existing game: `wii/hm64/` for NuSystem
games, `wii/sk2/` for plain libultra.

- **Makefile**: which decomp sources to compile (everything the original links
  except the libultra pieces the runtime replaces), and the include paths and
  defines the decomp uses.
- **Memory layout**: N64 RAM (0x80000000 to 0x80400000) is the start of the
  Wii's memory and the program is linked above it, so fixed buffer addresses
  just work. Decompiled code also depends on which variable sits next to which
  (overflows by one into a neighbour are common), so `n64rt/gen_layout.py`
  puts variables at their N64 addresses. List those ranges in
  `N64_FIXED_RANGES`, leaving out every overlay range: the game copies
  overlays into them at run time, over anything placed there.
- **ROM positions**: segment symbols (`<seg>_ROM_START`) come from the
  decomp's ELF. If the decomp compresses segments after linking (Dr. Mario
  64), those describe its uncompressed build, not the player's ROM: recompute
  them from the ROM's own segment table, or every cartridge read lands in
  the wrong place.
- **Code the boot copies in**: if the boot code copies (or decompresses) the
  main segment out of the ROM and jumps to it, patch it to call the entry
  function directly; the port has that code built in.
- **game.conf**: the settings the tools read, including `tick_addr`, a 32-bit
  value that changes once per game logic step (a frame counter, or the
  `rand()` state). Both sides of a test count frames by it.
  `sources=<folder>` if the decomp keeps its `src/` and `include/` in one.
- **package/**: `meta.xml` and an icon. Draw the icon yourself; never use the
  game's art.

Done when: `make SHOTS=1` builds and the test build reaches the title screen
in Dolphin (`wii/run-headless.sh wii/<game>/<game>-wii-test.elf 60`).

A decomp only ever built with IDO may not get through GCC's
preprocessor at all: macros that paste tokens into invalid ones, that rely
on being called with fewer arguments than they declare. Preprocess with
clang with `-fms-extensions -Wno-invalid-token-paste` (it splits the tokens
again as IDO did) and compile its output with GCC; data
built by macros only IDO expands right can be taken from the decomp's own
ELF at build time. `wii/tools/compare_data.py`
compares the initial data both builds place at the N64 addresses.

## 3. Static checks

```bash
source toolchain/env.sh
wii/tools/static_checks.py <game>
```

Each check comes from a bug a port actually had:

| Check | What went wrong | Usual fix |
|---|---|---|
| overlay-call | Code that is always loaded calls an overlay by address. The original reached whichever overlay was loaded; the decomp named the address after one of them; the port links all overlays at once, so on Sunny Mountain it ran a Linda's Castle function. | In the patch, call the function of the overlay that is loaded at that point, under `TARGET_WII` |
| dropped-arg | `((void (*)(void))fn)()`: the original left the argument in a register | Pass the argument explicitly (read the original's assembly to see what it was) |
| arg-count | A prototype with fewer parameters than the definition; callers through it pass garbage. Also a call of a function the file never declares, with fewer arguments than it takes: on the N64 the value was still in its register from the line before, on the Wii that is luck (Banjo-Kazooie had seven; they worked until another build option moved a register) | Same; or show that the parameter is never read on those paths |
| arg-order | An argument `(p = 0, x)` that assigns a variable another argument of the same call reads; the original compiler evaluated left to right, GCC may not (a game hung) | Drop the assignment under TARGET_WII when it has no later use |
| short-array | A struct member declared `T name[1];` with more members after it, indexed past 0. Decomps write `[1]` where the size is unknown; GCC assumes the index is 0. Pilotwings 64 found no free object transform, so the title logo and the aircraft were never drawn (the game's own warning, in the test log, said so) | Declare the real size under `TARGET_WII` |
| loop-option | The Makefile lacks `-fno-aggressive-loop-optimizations`: GCC takes an array's declared size for the most a loop over it can count to. Harvest Moon 64's loops run to 9 over a rucksack of 8, so `storeTool` became `return 1` and nothing bought in a shop was stored | Add the option |
| wrap-option | The Makefile lacks `-fwrapv`: GCC takes signed sums and products never to overflow and rewrites comparisons on that ground (`a*b - c*d >= 0` as `a*b >= c*d`); on the N64 they wrap round, and fixed-point code (ground heights, collisions, random numbers) can get there | Add the option |
| endless-loop | A loop runs until a pointer into one variable reaches the address of the next. GCC decided pointers to different objects are never equal and dropped the exit: Snowboard Kids froze at boot, having overwritten all memory | `-fno-tree-pta` for the game code (or a patch) |
| return-type | Callers that declare a function to return 8 or 16 bits where it returns 32 (or the other sign), or a value where it returns nothing. On the N64 a function cut its own narrow parameters down, and GCC's callers a narrow result (IDO's do not: they use the whole register); GCC on the Wii expects the other side to have done it. BattleTanx's random numbers were used with all 32 bits: `rnd() * range / 65535` gave garbage for the speed, turn and size of its debris | `include ../narrow.mk` before the rule for the game's files and `narrow_calls.py` in it (see `wii/bt1/Makefile`): it cuts results and arguments at each such call. `wii/tools/narrow_calls.py list <source>...` in the decomp's folder shows them. A function without a return value gave what was left in the register: right on the Wii too when its last act is a call, else write the value down |
| struct-arg | A function that takes a struct by value where a caller declares three numbers in its place, or the other way round. The N64 passes both in the same registers; the Wii passes a struct as the address of a copy, one register, and the function reads the rest from whatever lies in the others. The shadow check cannot see it (its C is built for the N64's processor). BattleTanx's spinning markers got an address and two leftovers for their place. Also a struct of 8 bytes or less as a result: in registers on the Wii, through a hidden pointer on the N64 | The caller's declaration under `TARGET_WII` as the function takes it, passing the members (`*(s32 *)&position.x` where it takes a float's bits) |
| lost-result | The same through a cast, `((s32 (*)(void))f)()`, with `f` defined `void` in the same file: GCC puts `f` in line and nothing holds the value any more. Hot Wheels' `Save_NewId` gave every driver and every save the number 0 | A function that returns it, under `TARGET_WII`. With `f` in another file the value is usually still in r3; look at the Wii's code |
| two-names | One address reached under two names in the same function (or a same-file function it calls, which GCC may inline): a field, index or `&x + k` of one variable that is another variable. GCC takes different variables never to overlap and reorders or drops accesses between them: Hybrid Heaven's `fileStreamEnd` cleared `D_8008D54C[4]` (= `gMainWork.unk42A0`) around an inlined `fileStreamBegin` that sets it; the clear was dropped, every file stream stayed busy and the next room change was refused (the intro skip hung, fights never started) | One name under `TARGET_WII`, e.g. `#define D_8008D54C ((u8 *)&gMainWork + 0x429C)` after its last declaration. Safe shapes to mark reviewed: a read of one name before a write of the other, separate branches or calls, a real call in between. Also a variable that begins in the middle of another (a byte of a number with a name of its own), read after the whole was written: BattleTanx, both Elmo games, Jeopardy! and others used last frame's value; `#define PART (((u8 *)&WHOLE)[3])`. Some decomps name a variable twice on purpose, so that IDO reads it again: make those one name for the whole game (an `aliases.h` of `#define` lines, included before every file; Hybrid Heaven's `hh_fix.py` joins `B_`, `D_` and `func_` names of one address). `#pragma weak A = B` does not help, GCC still takes them for two |
| side-by-side | A local's address goes to a function while the local declared after it is only ever written, or only ever read: the function was meant to use both, a vector in three separate variables the N64 build had side by side. GCC puts them where it likes. Snowboard Kids 2's rising puffs started at two coordinates of rubbish; Wheel of Fortune's clock lost its fractions of a second | An array under `TARGET_WII` (or `sp_frame.py` in the Makefile, for a decomp that names its locals by their place, `sp18`) |
| placement | A variable did not land at its N64 address, so an overflow hits a different neighbour. With four controllers, a write to the fourth stick value wiped the connected-controller mask. | Usually a section attribute the Makefile's `sed` does not strip |

Fix each finding, or add it to `wii/<game>/checks-reviewed.txt` with the
reason it is harmless.

For many arg-count and dropped-arg findings at once (Hybrid Heaven had 166),
`static_checks.py <game> | wii/tools/argregs.py <game>` finds each call in
the original's disassembly and says what the original passed for the missing
arguments: the caller's own parameter ("incoming a1", often a routine
decompiled with fewer parameters than it receives), a value set just before
the call, or what an earlier call left behind. `--fixes <file>` writes the
first kind as ready-made fixes; `--callers <function>` and `--exit <function>`
follow a value up or down one call. Its walk is linear: where it says
"branch target between", check the path by hand (it reads across `if`s that
return). Hybrid Heaven keeps its fixes in `wii/hh/argfix.txt`, which its
pre-pass applies, rather than in the patch.

Then the slow one (2 to 6 minutes a game, at low priority):

```bash
wii/tools/bounds_check.sh <game>
```

It compiles the game with GCC's analyser and lists code that reaches past its
own local variables. The N64's neighbour on the stack was what the code meant;
the Wii's is something else. Three kinds so far: an array reached through the
one before it (Turok 2 lit its actors at random), a later argument read by
stepping past the first (`p = &arg0; p[1]`: Hybrid Heaven's item menu took a
random row), and a store past the end of a local structure (the N64 put an
argument back in its own place there: here it overwrites whatever follows).
Fix each under `TARGET_WII`; none may be left. (A write through a list whose
length the game keeps small, or in a function nothing calls, is no fault:
note it and go on.)

Likewise for variables nothing ever sets (1 to 4 minutes a game):

```bash
wii/tools/uninit_check.sh <game>
```

The ports are built with `-ftrivial-auto-var-init=zero`, so such a variable is 0
on the Wii; the N64 read whatever the place on the stack or the register held.
Three kinds so far: the rest of something declared too short that the function
or one it calls does fill (Wheel of Fortune's wedges stayed at 0, 0, 0; in
BattleTanx 2 the kind of thing a computer's tank had run into, so it never
looked for a way around), a value left by the function called before, always
the same (whether to free a scene's objects: always yes on the N64, no on the
Wii), and chance, or a use without effect. Look at the original's code for the
place it reads, then for what wrote there last. Join the first kind to its
neighbour and set the second to its value under `TARGET_WII`; note the third
and go on. The function check cannot see these: the C is built for the N64
there, and often lands on the same place.

`MAYBE=1` in front also names variables that only some ways through a function
set. Those are many (about 500 in all games) and read quickly: a `switch` over every
value there is, a flag tested twice. None was a fault so far. Where the
original does read a leftover (a byte in Perfect Dark's shrunken grey
textures), its result in the test's memory dumps tells what it was.

After the first test build, look for functions GCC threw away:

```bash
wii/tools/shrunk_check.py <game>
```

It lists the functions that came out less than half as big as the N64's and
call nothing else, with their first instructions. A handful of lines, mostly
harmless; a function that does work in the source and is `li r3,1 ; blr` here
is a bug no test may have met: Harvest Moon 64's `storeTool` (above), and
seven functions of Hybrid Heaven called without the model they take, which
GCC turned into `return 0`.

And the calls no check by name can follow, those through function pointers
and C++ virtual tables (2 to 4 minutes a game):

```bash
wii/tools/ptrcall_check.py <game>
```

It compares each such call with the original's machine code and lists those
where the original set an argument register the C does not pass. "sure" ones
are faults. For the "maybe" ones look at the function the pointer holds: if it
reads the argument, pass it under `TARGET_WII`. Most exposed is C marked
NON_MATCHING: Tony Hawk's script runner called `vt->e8.fn(o)`, the comment
above it puzzled over an extra `andi a1,v1,0xFFFF` in the game, and that was
the missing argument, the script command itself.

The strongest check of all runs the original's code and the port's C side by
side (seconds to minutes a game):

```bash
wii/tools/shadow/shadow_sweep.sh <game> [test ...]   # dumps, then the check
wii/tools/shadow/shadow_check.py <game> <dump ...>   # again, after a fix
```

The sweep plays the game's tests on the original and saves the console's
memory a few times in each. On each dump a small N64 processor
(`wii/tools/shadow/shadow.c`) runs the game's own frame function, and at every
call of a function the port has in C it runs that C too, built by the port's
own Makefile for the N64's processor, from the same state. It compares the
value returned and every word of memory the two left behind, and names the
first that differs. What the original itself leaves unset (padding, unused
bytes of a message) it recognises, by running the original again over other
leftovers. `wii/<game>/shadow.conf` says which function draws a frame, or
whose endless loop to run a pass of, and what not to compare;
shadow_check.py's head explains its lines (also for a decomp with no ELF, for
code run through the TLB, and for games with 32 float registers of 64 bits).
Functions that "stop" with a read at address 0 call something it has no
address for. Give it the header that renames the decomp's libultra
(`names=`), and link the port's own C for the original's assembly (`with=`),
which gets it checked too: Donald Duck went from 800 functions compared to
1,038.
A few hundred to over a thousand functions a game are reached, and a difference is one of:

- a fault: Diddy Kong Racing's untextured ground was not solid (the C beside
  its handwritten collision code had never been right);
- arithmetic the N64's compiler did another way: IDO turns an unsigned number
  into a float in two rounding steps (as a signed one, then 2^32 added), GCC
  in one, so every `random() * (1.0f / U32_MAX)` of Perfect Dark
  was off in its last digits;
- one address under two names that no static check saw (through a pointer or a
  macro): Hybrid Heaven's play clock;
- a variable of the function's own that is too small: the C loses a register
  it had to give back, or jumps nowhere. The N64's compiler had left something
  unused behind it;
- something the port does differently on purpose: `skip=` it, with the reason.

Read its line "use or leave something the original never set" too: the port
starts such variables at zero, and zero may mean something. Pilotwings 64
compared each level sound with a number set on one island only; with zero
nearly every sound of the other levels got a new volume and pitch each frame.
Unused halves of a message or fields nobody reads are the harmless rest.

The frames run what those moments of the game run. For the rest, add made-up
calls:

```bash
wii/tools/shadow/shadow_check.py <game> <dump ...> --frames 1 --fuzz 60
```

Every function the original keeps in memory is called 60 times, both ways,
with arguments seen in real calls or made up to fit its types, over memory in
which a few of the words it reads were changed. That reaches half to three
quarters of a game's code (one to five minutes a dump), and names each
function that came out different with how often, what differed and the
arguments. Many of those are nothing: seven players in a game for four,
overlapping pointers, a library function whose address in the original is
unknown ("read of 00000000 at 00000000"). Read them from the top, where a
function differs in every call or in half of them, and leave a case that needs
a value the game never has, but only after finding which value that is: "0
instead of a random number" was passed over once and was Hot Wheels' driver
numbers. It found, all in code no test had caught:

- text put together below its own buffer, where the Wii has the saved return
  address (Snowboard Kids' prize money);
- a value read a moment before it was written, because the decomp gives a byte
  in the middle of a variable a name of its own: `#define PART (((u8
  *)&WHOLE)[3])` under `TARGET_WII` (seven games; static_checks.py's two-names
  now looks for these);
- three places in Rugrats: Scavenger Hunt where the decomp's C is not what the
  original does, though it is marked as matching. A decomp can be wrong
  (BattleTanx's `spawn_unit` too: an `else` the original does not have);
- negative numbers turned into unsigned ones, below.

**Negative numbers into unsigned (IDO games).** C leaves open what `(u8)x` is
for a negative float. IDO's code gave all ones (0xFF, 0xFFFF), the Wii's gives
the low bits of the negative integer. Hybrid Heaven computes a colour as
`(u16)(u32)(sin(a) * 40.0f) + 0x96`: on the N64 it rests at 0x95 for half of the wave,
here it swung down to 0x6E. A decomp whose files go through rewriting steps
gets IDO's rule for every written-out cast from `wii/tools/ido_unsigned.py`
(last step; `wii/hh/Makefile`). For the conversions nobody wrote a cast for,
and for other decomps:

```bash
wii/tools/number_check.sh <game> [test ...]
```

builds the game with GCC's own checks for such numbers, runs its tests and
lists every place that got a negative one, with the number (games with
`ido=yes` in `game.conf`; KMC GCC did as the Wii's compiler does). Give those
that can be seen or that the code goes on to use the original's result under
`TARGET_WII`. The same run, in every game, watches for two things the
processors do differently: a shift count past 31 that `shift_count.py` missed,
and a division by zero (the N64 stops, the Wii goes on with any number, so one
means the port got a value the original never has). And it lists indexes past
the end of a function's own array: what lies there on the N64 is another
variable or nothing, in GCC's frame it may be a saved register. Give the array
the room it needs under `TARGET_WII`. Overruns of the game's own variables are
only counted (`ALL=1` lists them): those stand at the N64's addresses with the
same neighbours.

**Unsigned bit-fields (IDO games).** IDO takes `u32 alpha : 8` for an unsigned
number in a sum, GCC (and the C standard) for a signed one. `alpha - 10 < 0`,
`(alpha - 10) / 2` and `(f32)(alpha - 10)` differ once the sum is below zero.

```bash
wii/tools/bitfield_check.py <game>
```

lists the places (one to four minutes). Read the `minus` ones: where the sum
does go below zero, a cast to `u32` under `TARGET_WII` gives the original's
result. The original's code shows which it is: `sltu` or `slt`, `srl` or `sra`.

**Wrong constants.** A decomp proves its C by the machine code it compiles to.
The numbers with a fraction lie beside the code, and when a decomp does not
compare those too, a wrong one stays. BattleTanx 2's burning hand on the 3DO logo
spread its light with `life * 3.0f / 64.0f` where the game divides by 4.

```bash
wii/tools/shadow/const_check.py <game>
```

lists, for each function, constants the original loads and the C does not have
(seconds; it reads what the last full shadow_check.py run left). The values
come with their addresses: one in the game's variables is no constant, and one
made by a macro (`DTOR(30)`) is a false alarm. A handful a game is left to read.

**One place under two names.** The function check builds the C for the N64, so it
does not see what GCC does for the PowerPC alone. Decomps name data by its
address, and one place often has two names (`D_800631EA` is the sixth
halfword of `gMotionHeader`). GCC takes two variables never to overlap and may read one
before it has written the other. In Hybrid Heaven each motion got the length of
the motion loaded before it.

```bash
make -C wii/<game> SHOTS=1
wii/tools/shadow/alias_check.py <game>
```

lists (seconds) every such place the compiled code reaches by two names, one of
them writing, with the order of reads and writes in both programs. The same
order is harmless; a read that the source has after the write is a fault. Give
both one name under `TARGET_WII`. static_checks.py's two-names reads the source
instead, and misses fields with a name.

Handwritten assembly deserves a check of its own, on random numbers and with
awkward arguments (output on top of input, both lists empty):
`wii/tools/mipsrun.py` runs single functions of both from Python, and
`wii/dkr/tests/check_asm_c.py` and `wii/pd/tests/check_asm_c.py` are examples.
Such C is often marked NON_MATCHING or "functionally equivalent", which nobody
has checked: look for the order of additions, rounding (`cvt.w.s` rounds to
the nearest, a C cast cuts off), registers a callee changes that the caller
reads afterwards, and branches the C left out.

If the decomp has a PC port of its own, read what it changed
(`grep -rn 'TARGET_PORT\|AVOID_UB' src`): most of it is for 64-bit pointers
and little-endian data, but some repairs code that leaned on the N64's
compiler or memory layout, and the Wii build needs that too. Turok 2 had five
(`wii/turok2/NOTES.md`): one array reached through the end of another gave
every actor random lighting, and a full weapon wheel wrote past two arrays.

Done when: the script reports `0 to look at`.

## 4. Equivalence tests against the original

The original ROM runs in headless Mupen64Plus (`wii/reference/`), the port in
headless Dolphin, both driven by the same script of button presses and
screenshot requests. Frames are counted in game logic steps, so frame N is the
same moment on both sides.

1. **Take the workflows from the decomp, not from playing.** Find the
   variables that say where the game is, each declared with an enum: the
   screen or main mode (the switch in the main loop), the kind of game
   (players, versus), the game mode, the course or stage, the story scene.
   Name each in `game.conf`:
   `state=<symbol> <size> <header> <enum>` (e.g.
   `state=main_no 4 include/main.h enum_main_no`). Test builds log every
   change of these, and `wii/tools/state_coverage.py <game>` (also at the end
   of every report) lists each value with the tests that reached it. Every
   value is a row of the coverage list; one no test reaches is a workflow
   without a test.
2. **Follow each screen's exits.** For every screen, read the function that
   runs it (what it returns, which menu entries lead where) and list where
   each choice goes: the game-over menu's Replay / Redo / End, back to the
   title, quitting a mode halfway, a second game after the first. Bugs hide
   in the second visit to a screen (Dr. Mario 64's white screen came after
   End, from resources the first visit used up), so a script should go
   through a screen, leave it and come back.
3. **List every mode** in `wii/<game>/tests/README.md` from the two lists
   above: story or main mode, each multiplayer count, each course or area
   type, minigames, options, credits, saving. This is the coverage list.
4. **Write a script per row**, `wii/<game>/tests/<name>.txt`, starting with a
   `# covers:` line. Commands: `shot <frame>`,
   `press <frame> <frames> <buttons> [port]`,
   `stick <frame> <frames> <x> <y> [port]` (ports 1-4), `pak` for a
   blank Controller Pak in controller 1 on both sides (`pak from <test>`:
   the pak another test ended with, on both sides, to load a save at
   start-up; run that test first; the port's comes from the log's PAKDUMP
   lines, as Dolphin keeps its last SD card write unflushed), and
   `poke <frame> <address> <value>` / `pokeb` (one byte) to set values in
   N64 RAM on both sides, e.g. unlock flags, money and shop stock on a fresh
   save. For a variable in an object the game allocates (its heap is not
   at the same place on both sides), `pokep <frame> <pointer> <offset>
   <value>` stores at the address a global pointer holds plus the offset
   (Tony Hawk's score). To find such a variable, `dumpram <frame>` (port
   only) writes the game's RAM to `<save>.ram<frame>` on the test SD card
   (`7z e wii/dolphin-user/Load/WiiSD.raw 'n64wii/<game>/*.ram*' -r`):
   compare two dumps for the words that changed as the screen did, then
   look for a global that points at the object. The address can be a variable name, `<symbol>[+<offset>]`: the
   runner gives each side its own address. Use a name for a `static`
   variable: the port keeps only global variables at their N64 addresses.
   The original's address of a static goes in a `game.conf` line
   `addr=<symbol> <hex>` (no N64 symbol says where it is). The value may be
   an address too, `&<symbol>`: a function's differs on the two sides
   (Goemon's next scene is a function pointer). For modes a new
   save keeps locked, poke a whole save file into the game's in-RAM copy of
   the EEPROM before the file menu opens, so the game loads it as a real
   save, instead of poking the unlock flags it would reload over
   (`wii/pw64/tests/make-save.py`). Find frames by
   running a script with frequent shots first. For a game whose logic
   runs a variable number of ticks per drawn frame, `clockstep <symbol>`
   makes the script's frames count game time: each drawn frame adds the
   variable's value (1-30) instead of 1, so both sides reach a frame
   number at the same game time (Diddy Kong Racing: `sLogicUpdateRate`,
   frame numbers doubled, `tests/race-gametime.txt`). Timers then agree;
   physics that depends on the step size still drifts. A `clockticks` line
   makes the reference count by how much `tick_addr` rose instead of one per
   controller read, for a game that reads the controller less than once a
   step when the emulated N64 is busy (Elmo under water). When a load takes a
   different time on the two sides (the port reads the ROM at once),
   `sync <frame> <symbol>` lines them up again: the script's frame becomes
   `<frame>` when that 32-bit variable first turns nonzero, and counting
   waits at `<frame>` if it gets there first. Put no shots or presses
   between the load and `<frame>` (Hot Wheels: `gRaceSimTime`,
   `tests/race.txt`). A word that is already set earlier (by the boot, a
   menu) is cleared with a `poke` at the load and watched only from there
   with `from <frame>` at the end of the line (Turok 2: the cinema's
   "player put back" word ends each level's opening cinematic,
   `tests/river.txt`). With `ge <n>` at the end it waits until a counter
   has reached n: Scooby-Doo's steps in a room, as the original starts one
   by catching up on the retraces that passed while it loaded
   (`wii/scooby/tests/chase-ski.txt`).
   The reference's clock (`osGetTime`, `osGetCount`) runs 3.85% fast
   against its frames (mupen64plus counts video clock cycles, 48.68 MHz,
   where the console's counter runs at 46.875), so cutscenes that step
   by the clock pull ahead of the port's. A `refclock` line runs the
   port's clock at the same rate (test builds only): Turok 2's boot
   intro went from 30 frames apart to matching (diff 35 to 6).
   To pin a random outcome, set the game's random seed on both sides. A
   `poke` at a frame is not enough when the outcome is drawn right after a
   stage change: the two sides read a frame's values at different points
   of the game's step, so a different number of draws falls between the
   poke and the load, and any runtime change moves it. `pokeif <frame>
   <watch> eq|ne <value> <address> <value>` stores at every controller
   read from `<frame>` on while the watched word compares true: set the
   seed while the load is pending, after the menu's last draw (Perfect
   Dark: `pokeif 3390 g_MainChangeToStageNum ne ffffffff g_RngSeed+4
   12345679`, `tests/combat-sim.txt`). Count the draws with `peek` lines
   on the seed before relying on it. Look for a second generator seeded
   from the first (Hot Wheels' AI, `gAiRandSeed`, from `rand()` in
   `Ai_Init`) and hold it too, until a word that changes only after a
   controller read on both sides (Hot Wheels: `gRacePhase eq 0`, until
   GO; the race clock turning nonzero comes in the same step as `Ai_Init`
   on the port). Peeks of the seed every frame through a load show
   whether the two sides draw the same number of times there; if they
   do and the outcome still differs, the order of the draws inside the
   load differs (Turok 2's spawn, `wii/turok2/NOTES.md`). The
   original's `break` lines need the emulator's debugger, which does not
   come on here (input_script prints "debugger on" when it does).
   A game with recorded demos on its title screen has the strictest test
   there is built in: the same buttons must lead to the same end, so one
   last digit off anywhere shows up seconds later. Play each demo on both
   sides, `peek` a word that sums up the run (the random seed, the player's
   position) every 25 frames, and halve the gap where the two first differ
   with more peeks until one frame and one function are left
   (`shadow_check.py` on a dump of that frame names it at once). A script
   line `# same at the end: <address>` makes the runner fail the test unless
   the last value peeked there is the original's.
5. **Run them**: `wii/tools/run-tests.sh <game> [names]`. The runner builds
   the test program, runs both sides (the original's results are cached
   while the script is unchanged), compares and writes
   `wii/out/<game>/report.md`.
6. **Review** each test: start with `first-diff.png` (the first frame where the runs differ, beside the last that matched, with a difference map), then `compare.png` at full size where needed. Small contact sheets
   once hid that every racer in Snowboard Kids 2 was invisible. Every
   difference needs a reason.
   After a change to the runtime's drawing, also `wii/tools/spot_check.py
   check`: small spots that matched the original when the pictures were last
   kept (`save`) and do not now, in several pictures of a test. A picture's
   score does not show them.

A test passes when the port made every screenshot and its log is clean:
`wii/tools/logcheck.py` reports invalid memory accesses (Dolphin carries on;
a real Wii crashes), runtime errors, GPU lock-ups, stalls and unimplemented
display list commands.

7. **Strict pass** before a build goes to the user's Wii:
   `N64RT_STRICT=1 wii/tools/run-tests.sh <game> [names]` (results in
   `wii/out/<game>-strict/`). Dolphin then runs closer to the hardware,
   several times slower: a bad memory access or a jump to a non-Wii address
   stops the program as it would on the Wii (MMU), the CPU's data cache is
   emulated (data the runtime wrote and did not flush is not yet there for
   the GPU, audio or SD hardware), one CPU thread with the GPU in step. Its
   first run found Goemon jumping to a stage init at its N64 address
   (0x08000000) that plain Dolphin let pass. Some timing differs from a
   normal run; what matters is crashes and the log.

   **Software GPU pass**, for how the picture looks on the Wii:
   `N64RT_GPU=sw wii/tools/run-tests.sh <game> [names]` (results in
   `wii/out/<game>-sw/`; with `N64RT_STRICT=1` too, `<game>-strict-sw/`).
   Normal runs draw with Vulkan on the PC's GPU, which smooths the frame
   and clips and rasterizes by its own rules; Dolphin's software renderer
   reproduces the Wii GPU's. Pilotwings' menus (2026-12-07): 0.2-0.9% of
   pixels differ from the Wii's own frames in software, 8-12% in Vulkan.
   12-22 times slower (Goemon's demo 12 minutes, Pilotwings' hangglider 37):
   key tests only, in the background. It needs an invisible X display:
   `wii/tools/get-xvfb.sh` once. Not yet shown to catch the thin-line
   cracks of 2026-12-07 (no test frame, Wii or Dolphin, had one in view).

   **Accurate reference**, for what the original looks like where the
   reference's usual video plugin (Glide64mk2, which draws from the
   display lists) guesses: `REF_GFX=angrylion wii/tools/run-tests.sh
   <game> [names]` (results in `wii/out/<game>-angrylion/`; `ref_gfx=angrylion`
   in game.conf for every run of a game) draws the original with
   angrylion-rdp-plus, which does what the N64's RDP does,
   pixel for pixel: the combiner's NOISE, dithering, coverage, the VI's
   filters. `wii/tools/get-angrylion.sh` once builds it from source into
   `toolchain/mupen`, with the low-level RSP it needs (sound stays
   high-level). It shows the black margins a TV hides: `ref_crop=x0,y0,x1,y1`
   cuts them off. `ref_shot_late=<steps>` takes the original's picture that
   many steps later, where the port's is of the step itself (try 0 to 3 on a
   recorded demo; Donald Duck: 1, differences from 8.6 to 2.1).
   Hybrid Heaven's demo (2026-12-20, now its `ref_gfx`):
   about as fast as Glide64mk2 with the interpreter the game already needs;
   median diff 6.6 against 19.8. Glide64mk2
   drew its opening static flat pale cyan; angrylion showed grey-cyan
   grain, as the port drew it, but coarser (the RDP's 8 noise levels,
   half of them clamped to black or white: `noiseLevels`, gfx_gx.c).
   **The original alone**: `wii/reference/run-reference.sh <script> <folder>`
   (`N64RT_ROM`, `N64RT_RAND_ADDR` = the game's `tick_addr`; `REF_TIMEOUT` in
   seconds, not `timeout`, which leaves the emulator running). Up to three
   run side by side (`REF_JOBS`), each in a folder of its own, and at full
   speed, so try a new script here before the port runs it.

   **A game that goes by measured time**, one step after another as long as
   the last took: the two sides never play alike. Give both a fixed step.
   Donald Duck's engine has one for its playback modes: `poke 1 <address>
   <instruction>` changes the original's `playback_mode` to answer that mode
   (one instruction in a delay slot; at frame 1, before the function first
   ran, as the emulator's recompiler keeps what it has seen), and the port's
   test build looks for the same poke (`ddgq_test_poked`). The same for its
   random seed. Then scripted play matches step by step (`tests/tour-*.txt`).

   **Inside the original**: `break <pc> <address> <words>` in a script
   logs memory ("BREAK" lines in the reference's log) each time the
   original runs that instruction, and `breakpoke <pc> <address> <value>`
   stores a value there, e.g. a variable at a function's entry (the
   addresses from the decomp's map). Reference only (the port ignores
   them), and only under the interpreter, as the recompiler does not stop:
   `REF_SET="Core[EnableDebugger]=True;Core[R4300Emulator]=1"`. Perfect
   Dark hangs at its title under every interpreter setting (frame 1304),
   so for it use `peek` lines and counts of the seed's draws.
   **Sound against the original's**: `AUDIO=1 wii/tools/run-tests.sh
   <game> <test>` keeps the port's sound (Dolphin's dump) and compares it
   with the reference run's `ref-audio.wav` (`wii/tools/audiocompare.py`):
   each 5-second window of the original is matched with the stretch of the
   port's that fits it best (the loudness envelope, a few seconds either
   way), and `audio.txt` gives the offset, how well it matches, the
   loudness and the low/middle/high share of each; `audio.png` the two
   spectrograms. A window marked "silent on one side" with a good match
   around it is a sound missing; "poor match" next to a jump in the offset
   is timing (a load, a wait) more often than sound. An older reference run
   may lack `ref-audio.wav`: delete its `ref/script.txt` to run it again.
   Wheel of Fortune (2026-12-20, its tests README): the same sounds, within
   0.8-1.3 times the loudness.
8. **On the Wii itself**, for what Dolphin cannot show:
   `wii/tools/hw-test.sh prepare <game> <test>` puts the test program on
   the SD card (launcher entry `<game>-test`) with the script and `sdlog`;
   the user starts it and lets it run; `wii/tools/hw-test.sh collect <game>
   <test>` copies its log (screenshots included) back and compares it with
   the original like a Dolphin run (`wii/out/<game>-wii/`). The test
   program uses its own save files (`<game>-test.sra`/`.mpk`), so the
   player's saves are safe.

   Many tests with one trip of the card: `wii/tools/hw-batch.sh prepare
   [game[:test,test] ...]` (no games: every game with tests and its ROM on
   the card) puts the test programs, the scripts and a queue in
   `sd:/n64wii/batch`, with the launcher. On the Wii the user starts
   n64toWii from the Homebrew Channel and leaves it: the launcher runs the
   queue by itself (each script to `<game>/test.txt`, the test program,
   back to the launcher on its `quit`, the log moved to
   `batch/<game>-<test>.log`) and says when it is done.
   `wii/tools/hw-batch.sh collect` copies the logs back, compares each test
   like `collect`, writes `wii/out/hw-batch/health.md` (`hwhealth.py`: the
   game's frame rate and sound level on the Wii against Dolphin's run of the
   same test, between screenshots, and GPU lock-ups; SLOW under 90% of
   Dolphin's rate, DIPS when only its slowest tenth is, QUIET under a third
   of its sound, GAPS when the sound ran out 4 times in any 4 seconds
   without a screenshot, DROPS when the 60 fps setting is on and fewer pictures
   reached the TV than in Dolphin), and clears the batch
   off the card. A test meant for speed (`speed-*`) takes three screenshots
   only, over a minute of play, as the Wii stalls while it writes one; a
   line `# ff-before: <frame>` keeps the fast-forward out of its menus. Any
   test can be named with settings on, here and in `run-tests.sh`:
   `<test>+240p`, `+60fps`, `+smooth`, `+far` (draw distance), and `+speed`
   for three of its screenshots only (`wii/tools/test_script.sh`), as in
   `hw-batch.sh prepare sk1:speed-4p+240p,speed-4p+240p+60fps`. A test on the fatal
   error screen goes back to the launcher after 10 s, one whose main loop
   stops after 15 s (`debugfatal <frame>` and `debughang <frame>` try
   both), and the batch goes on. One that crashes (a CPU exception) goes
   back to the Homebrew Channel; started again, the launcher goes on with
   the next test (`progress.txt` in the batch folder says what ran). For when the Wii's Wi-Fi is unreliable (it was
   losing up to all of its packets, 2026-12-11). A game pinned to a runtime
   runs its tests on that runtime; one pinned to n64rt-1 is left out unless
   `RT_CURRENT=1` (its test programs cannot log to the card and would use
   the player's saves).

   Over the network instead, with the card left in the Wii and the Wii on
   the Homebrew Channel's main screen: `wii/tools/hw-test.sh net <game>
   <test> [test ...]` (it finds the Wii by its wiiload port on the home
   networks; `WII_IP=<address>` to name it). Each test program goes to the Homebrew
   Channel by wiiload with the argument `n64rt-net=<PC>:<port>`, fetches its
   script from the PC, sends its log back (`wii/tools/wii-net-test.py`),
   quits back to the Homebrew Channel after its last screenshot, and the
   next one follows; then all are compared as `collect` does. The PC's
   port 4300 (`WII_NET_PORT`) must be open. In Dolphin the same path runs
   with `net.txt` (one line, `<address>:<port>`) in the game's test folder
   and `wii-net-test.py --listen-only`.
   A test program that locks up goes back to the Homebrew Channel by
   itself: an alarm on the timer interrupt jumps to the channel's reload
   stub when the main loop has not run for 30 s, or when it never started
   90 s after launch (some programs froze before connecting, right after
   the previous test went back to the channel). Its log goes to the PC once
   a second, so a lock-up loses little of it; the hang and GPU lock-up
   reports also go to `n64rt-log.txt` in the game's folder on the card.
   Before that, after 8 s, a thread above the main loop sends a lock-up
   report ("n64rt lock-up" lines): the step the main loop was at, where
   it is and its callers (for addr2line), whether a send to the PC is
   hanging, and each game thread's state. If the log's lock is held (a
   send stuck), it goes over a second connection, which
   `wii-net-test.py` accepts. The PC gives up after 2 minutes without a
   line (`--timeout`). The script line `debughang <frame>` stops the
   main loop for good there, holding the log's lock, to try all this in
   Dolphin.
   The log's connection itself can wedge on the Wii while a new
   connection works (Perfect Dark): watched from the PC
   (`ss -tin`), IOS resends one old segment at growing intervals and
   ignores the PC's acknowledgements. A blocking send then never returned,
   and closing the socket from another thread freed it only sometimes; a
   non-blocking socket was worse (IOS answered "would block" to sends it
   had taken part of, so bytes went twice). So each send waits for room
   first (`net_poll`, timed on the Wii's own clock) and is at most 1 KB:
   with no room for 2 s the program connects again ("N64RT-NET RESUME"), `wii-net-test.py`
   answers with how many bytes of the log it has, and the program sends on
   from there (it keeps the last 256 KB it sent): nothing lost or
   repeated, and the PC carries on with the same log ("the connection
   stalled; the program resumed"). The script line `debugwedge <frame>`
   makes one send stick, to try it in Dolphin. A short text log leaves
   room on a stuck connection for minutes, so the PC also confirms what it
   has (the number of bytes, at most twice a second), and the program
   connects again after 8 s without news of what it sent; `debugmute
   <frame>` tries that. `menu <frame> [keys] [seconds]` opens the settings
   menu and presses keys, one every 20 frames (`u d l r a b`, `-` for none,
   `*` for a picture of the menu, frame numbers 900001 and up), then closes
   it, or leaves it open that long. `hands <frame>`: from then on the real
   controllers play, for a fault only a person can bring about: the log goes
   on over the network, and says each key pressed in the menus. `sendfile <path>` puts the end of a text file on the card into
   the log (a crash report, a settings file). With the wired USB adapter the Wii's whole network
   sometimes resets itself and is back about 20 s later (Harvest Moon 64, five
   times in 12 runs, 2026-12-30): the program keeps its log meanwhile, tries
   again every 5 s and says so in the log ("n64rt net note"). Before, it gave
   up after 2 s, and a test whose log just stopped ("no log for 120 s", no
   lock-up report) had played on to its end. Lost packets on the Wii's
   Wi-Fi are what sets this off, and they also break the transfer to the
   Homebrew Channel (stuck at a few percent, then "Error while receiving
   the application" until OK is pressed): `wii-net-test.py` pings the Wii
   first and waits for the loss to fall to 5%, and `hw-test.sh net` stops
   at a broken transfer.
   Screenshots go to the network and the card as QOI images in base64
   lines ("IMQ <frame> <w> <h> <part> <data>", `gfx_gx.c`), 40-220 KB
   each instead of about 480 KB of hex rows; Dolphin's own log keeps the
   hex rows ("IMG"). `log2png.py` reads both.
   The game's clock stands still while a test on the Wii sends a
   screenshot or its log (`clock_hold` in `plat_wii.c`): sending takes a
   good part of a second, and a game whose cutscenes follow the clock
   (Perfect Dark's) was otherwise seconds further on at each screenshot,
   so screenshots every 2 frames jumped across whole scenes.
   A test on the Wii leaves the card's `settings.txt` out (the player's:
   240p, 60 fps, double speed...) and uses what the Dolphin runs use
   (aspect stretch, the rest as shipped); the settings menu saves to
   `settings-test.txt`. Before 2026-12-08 tests used the player's file, and
   the sweep of that day ran Banjo-Kazooie, BattleTanx and Diddy Kong Racing
   in 240p (Banjo's 216-line picture then has 12-line
   bands, as on the N64, where Dolphin's fills the screen).
   Scripts that poke variables by name get the test build's addresses
   (`wii/tools/resolve_script.py`). `wii/tools/wii-sweep.sh [game ...]`
   runs every test on the Wii and in Dolphin at the same time and then
   compares the Wii with Dolphin frame by frame (`wii-vs-dolphin.py`,
   `wii/out/sweep/report.md`): where they part, Dolphin is not showing what
   the Wii does, or the runs drifted in time; the sheets tell which.

   Thin lines need full-size screenshots: a script line `fullres` dumps the
   whole 640x480 frame instead of every other pixel and line (four times
   the log). Pilotwings' `sea-high` uses it.

   **Fast-forward**: most tests replay the same boot, intro and new game
   before their few screenshots (Banjo-Kazooie's level tests: 7 minutes on
   the Wii for 5 screenshots at the end). A script line `fastforward
   <frame>` runs the game until that frame drawing nothing, sending no
   sound out and skipping its waits: whenever every game thread waits (and
   none waits for the GPU), the game's clock jumps to the next retrace,
   which comes at once. The game's own work takes as long as ever and each
   retrace is still a 60th of a second on its clock, so it runs as it
   would. `fastforward <frame> draw` draws meanwhile. The runners add the
   line (`wii/tools/ff_frame.awk`): FF_MARGIN (60) frames before the
   earlier of the first screenshot and the last input before it, so a menu
   that shows the frame drawn when it opens (Banjo-Kazooie's pause menu)
   gets one. `hw-test.sh net` and `wii-sweep.sh` fast-forward the Wii's
   runs by default (`N64RT_FF=0` not); `N64RT_FF=1 run-tests.sh` does it
   in Dolphin (results in `wii/out/<game>-ff/`). Banjo-Kazooie's
   `level-mm`: 415 s of game time in 31 s, the whole test 79 s instead of
   453. A game whose results change with it gets `fastforward=no` in
   `game.conf`: Perfect Dark's menus took other paths under it, drawn or
   not (2026-12-08; not understood). A game that sets something once in a
   display list the fast-forward skips gets `fastforward=draw`, which
   draws meanwhile: Rugrats sets its 512-wide scissor once at boot, and
   every test frame came out cut at 320 columns, on the Wii and in Dolphin
   alike with `N64RT_FF=1` (2026-12-18). A frame cut short or a state
   missing only in fast-forwarded runs points here. A game that waits in a loop on a
   variable (`while (slot == -1) {}`, fine on the N64) is never idle, so
   nothing is skipped: the log's "fast-forward could not skip: N times
   busy" line says so, and after 300 retraces with nothing skipped the
   log lists where each thread is. Give that loop a
   `plat_sleep_us(200)` under `TARGET_WII` (both BattleTanx games'
   framebuffer waits).

Differences that are normal:

- A few frames of timing (the port loads from ROM instantly), so fades and
  menus appear slightly earlier or later. Leave 15 or more frames between
  menu inputs.
- Random outcomes (CPU opponents, items) once the two runs drift apart.
- A one-step offset in when a text box starts. Harmless unless a press lands
  right at a page break: press A in dialogues 60+ frames apart, after each
  page has finished.

Before calling a split a timing edge, compare a counter the game updates per
step or per retrace on both sides (`N64RT_WATCH` in the reference,
`N64RT_DEBUG_FRAMES` or `N64RT_WATCH_SYM` in the port): Harvest Moon 64's
"timing" split turned out to be the runtime calling a game callback twice as
often as the N64.

Signs of a port bug, and where they came from before:

| Symptom | Cause found |
|---|---|
| Models missing, only some parts drawn | A display list command the renderer ignored (`G_BRANCH_Z` level of detail). `RT_EXTRA=-DN64RT_DL_TRACE=<frame>` logs a frame's commands |
| Wrong colours or textures | Texture memory (TMEM) loads, combiner or blender modes in `gfx_f3dex2.c`/`gfx_gx.c` |
| Missing far scenery, tinted areas wrong | Far-plane clipping, fog (a polygon next to the camera in the fog colour: fog for vertices behind the viewer) |
| Black picture while the game keeps drawing (Snowboard Kids' split screen) | The next frame was started before the runtime copied out the one waiting for its retrace |
| A menu ignores a controller or counts wrongly | A variable at the wrong address (placement) |
| A held direction moves a cursor twice, or timers run fast | The runtime called the game's retrace callback more often than the N64 does (once per game step in Harvest Moon 64, not every retrace). Watch the game's retrace counter on both sides (`N64RT_WATCH`) |
| Wrong object in one course or level | An overlay call (step 3) |
| A move does nothing (Snowboard Kids 2: no jump on releasing A) | Separate variables read as one vector (`(Vec3i *)&D_...`) in an overlay's address range, where the port does not keep N64 addresses, so they are not adjacent. Make them one array under `TARGET_WII` |
| A crash on entering one place, reads from addresses near 0 in the log (one house in Goemon's Great Adventure) | A function gets the address of a single variable and reads the ones declared after it as a table (`f(&kodomoPinkAnims)`); GCC laid the file's variables out in the reverse order. `wii/tools/scalar_tables.py <game>` lists such calls and says which variables moved. The cure for a whole game: `-fno-toplevel-reorder` in its `N64_CFLAGS`; then recompile everything (`$(OBJS): $(RT_STAMP) Makefile`, or an empty `BUILD=` folder), as a changed Makefile alone does not recompile the game's files, and check with the tool that nothing is MOVED |
| Freezes right after "starting game entry", and even the runtime's once-a-second retrace line stops | Memory, exception vectors included, overwritten by an endless loop (static check `endless-loop`) |
| Freezes right after "starting game entry", no game output at all | The boot code clears memory past the end of N64 RAM, over the Wii program (Diddy Kong Racing: `bzero(heap, RAM_END - start of variables)`). Check every start-up `bzero`/`memset` against 0x80400000 |
| A crash on a real Wii right after a draw function returns, with a saved register holding garbage (Snowboard Kids' board shop) | `sprintf` into a local buffer too small for its format: on the N64 the overflow hit spare stack space, on the Wii saved registers |
| "Invalid read" in the log | A bad pointer, often from one of the above. `logcheck.py` names the function |
| The renderer reads program code as a display list, or newlib's `free` crashes on a heap block overwritten with floats (Goemon's attract demo) | Data of an overlay built into the Wii program went through the game's "file base + low 24 bits" conversion (`fadeSegToRam`, `fileRamAddrAt`), directly or under a second name the decomp keeps only for matching (`undefined_syms.txt`). Pass addresses already in the program through. To find the writer: `N64RT_HEAPCHECK` (gfx_gx.c) walks the heap; call `plat_heap_check` after each game task |
| "Invalid read" inside libogc (Bluetooth, `lwbt`) soon after start-up, and the game stalls | The game wrote through garbage pointers into the Wii's own memory. Dr. Mario 64: its sample bank was read from the wrong ROM offset (compressed ROM, see step 2) |
| Backgrounds or panels black, or a texture of noise | The game draws a picture into memory and uses it as a texture later (Dr. Mario 64's game backgrounds). The runtime reads such pictures back from the GPU when the task ends; `n64rt gfx: picture drawn into memory ... read back` in the log says it happened |
| A sprite drawn with triangles squeezed, the rest of it missing (Dr. Mario 64's menu mascot) | Texture perspective correction off (`G_TP_NONE`): triangle texture coordinates count half. Handled in `gfx_f3dex2.c` |
| Opaque boxes where the original has translucent overlays (Dr. Mario 64's dimmed portraits) | A fill rectangle in one- or two-cycle mode, which goes through the combiner and blender. Handled in `gfx_f3dex2.c` |
| Objects missing although the display list code is fine (Pilotwings 64's aircraft and title logo) | The game never drew them: look for its own warnings. Games that keep a debug print function (`_uvDebugPrintf`, `osSyncPrintf`) can send it to `n64rt_game_vlog`, which test builds log as `game: ...` |
| Screen borders white where the original's are black | Texture rectangles combined from SHADE: a rectangle has no vertex colour, the RDP uses zero. Handled in `gfx_f3dex2.c` |
| An animation ahead or behind the original at the same frame (Pilotwings 64's intro) | The game moves things by its clock, not per frame; the two runs draw a different number of frames per second. Not a bug; compare the screen's state, not the frame, or use `clockstep` (step 4) |
| An old picture (another scene) or black laid over the game for as long as an effect lasts: being hit or dazed, night vision, scanners, a camera's lens (Perfect Dark) | The effect draws the frame buffer back over itself row by row: one LoadBlock and one texture rectangle per line. Only LoadTile out of a frame buffer was known until 2026-12-24, so the rows came from the N64 memory, which the port never draws into. Now `cmd_load` knows both. A game that reads the *last* frame (the buffer on screen, not the one being drawn) also needs `-DN64RT_LAST_PICTURE` in its RT_DEFS. No level tour shows these effects: look in the decomp for reads of the front and back buffer and write a test that turns each on (`wii/pd/tests/gadgets.txt`) |
| Haze on far scenery missing; or people, objects and the gun in hand at full brightness in dark places while the room is dark (Perfect Dark: Extraction, Infiltration, Air Base at night) | Fog the runtime did not know (`gfx_f3dex2.c`, `d->fog`). The RDP's blender mixes the fog colour in by the shade's alpha (distance, `G_RM_FOG_SHADE_A`) or by the fog colour's own alpha (`G_RM_FOG_PRIM_A`: a fixed amount, how a game shades an object to the light where it stands), in two-cycle mode or, with FORCE_BL, in one-cycle mode. Until 2026-12-24 only the first of the two in two-cycle mode was drawn. Glide shows both right |
| Some surfaces drawn with a texture that isn't theirs, stretched into streaks (Elmo's Letter Adventure's seaweed, undersea) | The second texture (TEXEL1, or TEXEL0 in the second cycle) taken from the next tile where the game never set one up. With texture LOD on (`G_TL_LOD`) and one level (`gSPTexture` level 0; always for a rectangle), the RDP reads the first tile for both. Handled in `gfx_f3dex2.c` since 2026-12-27; the log says "one texture level" the first time |
| A black hole in a wall, door or floor the camera is right against, the N64 showing the surface (Perfect Dark, Turok 2); a close model part cut open | The game's microcode does no near clipping, and the build doesn't say so. The setting is in the microcode's data: its table of clip planes ends in `0000 0000 0001 FFFF` (far) followed by the near one, `0000 0000 0001 0001` (z + w: it clips) or `0000 0000 0000 0001` (w alone: it does not). Not only the ones named NoN: the Fast3D of Perfect Dark and Pilotwings 64 does not either. Search the ROM (or the decomp's ELF, where the ROM's is packed) and give the runtime `-DN64RT_UCODE_NON` in the Makefile's `RT_DEFS`. Since 2026-12-24 the part between the eye and the near plane is drawn in perspective with its depth at the plane (`draw_triangle`, `at_near`) |
| Thin lines, borders and title bars missing in 2D menus drawn with a perspective matrix (Perfect Dark) | Quads exactly on the near plane (z = -w): rounding put them past it and GX clipped them. Handled by a small depth offset in `gfx_gx.c` (`NEAR_EPS`) |
| Floor (or any big surface near the camera) smeared and warped in wavy streaks for a frame now and then as the camera moves, in Dolphin and on the Wii alike; on the TV a flickering floor (Tony Hawk, F3DEX2.NoN games) | Under the no-near-clipping microcode a triangle reaching past the near plane was drawn all flat (x, y over w), which loses perspective-correct texturing. Since 2026-12-18 it is split (`gfx_f3dex2.c`, `draw_triangle`, `clip_and_emit` with near 2): the part beyond the plane drawn as usual, only the part past it flat (since 2026-12-24 in perspective too, its depth at the plane), both cut at the guard band. The log counts them ("triangles past the near plane split"); the test script line `noflatcut` brings back the old way, to compare. Floor brightness frame to frame is the measure: the original's jumps at most 10.7 in Tony Hawk's `stage-start`, the port's jumped 18.9 |
| Distant surfaces sharper or noisier than the original's | Texture LOD (mipmaps, `G_TL_LOD` with levels in `gSPTexture`): since 2026-12-18 the levels are put into one mipmapped GX texture (`mip_combiner`, `plat_gfx_tex_mip`; the log says "mipmaps at frame ..."). Sharpen and detail modes are not done. `N64RT_NO_MIPMAPS` builds without, to compare |
| Walls close by covered in a coarse, loud grain where the original has a smooth surface with a faint one | "Detail" textures (`G_TD_DETAIL` with `G_TL_LOD`): tile 0 is only a fine grain, the texture's own levels start at the next tile, and close up the RDP mixes the two, never less than the primitive colour's min level of the texture. The runtime drew tile 0 by itself. Since 2026-12-25 the grain is mixed into two extra, larger levels above the texture (`plat_gfx_tex_grain`); log line `grain over a ... texture` |
| A band of another player's sky across a view in split screen, in some frames only; or a sky drawn as raw RDP triangles a line off | The edges of a raw triangle (`G_RDPHALF_1` / `_CONT`) are given for the top of the scanline the first vertex is in, not for the vertex: on a nearly level edge that is hundreds of pixels. `rdp_triangle` since 2026-12-25 |
| Water (or another surface) in a wrong colour, and still where the original ripples | An 8-bit palette image drawn through RGBA16 tiles with TLUT mode on: the RDP looks the high byte of each 16-bit texel up in the palette. And `PRIM_LOD_FRAC`, which mixes two tiles by a set amount. Both in the runtime since 2026-12-25; log lines `16-bit texels looked up in the palette`, `PRIM_LOD_FRAC`. The usual reference renderer gets this wrong too: check with `REF_GFX=angrylion` |
| Thin lines (dashed or faint) along the edges of big triangles, the sky's or the ground's, on the Wii only, Dolphin clean (Pilotwings 64's sky, Goemon's stages) | Triangles crossing the near plane are cut in software (`gfx_f3dex2.c`, `clip_and_emit`); a shared edge's cut point came out a rounding apart in the two triangles (worked out from opposite ends), and the Wii's GPU shows the gap. Each cut is worked out from the edge's inside end; triangles far past the screen's sides are cut too, so the GPU never clips |
| Far scenery drawn in pieces across the sky in a Fast3D game, light strips and stepped edges along the horizon; the original shows sky there (Pilotwings 64 from high up: its sea) | The geometry lies past the far plane. Fast3D cuts triangles there, F3DEX2 does not (depth saturates), and the runtime had stopped cutting for all. `gfx_f3dex2.c` cuts at the far plane for the Fast3D family (`g.fast3d`). A test that looks far is needed to see it (`pw64/tests/sea-high.txt`) |
| A game slows to 8-16 frames a second after a stage or cutscene loads, in Dolphin and on the Wii alike; the log says "picture drawn into memory at <address> (320 wide...) read back" for addresses that are the game's frame buffers (Perfect Dark's opening cutscenes, 57 such addresses over its tests) | The game moved its frame buffers, and the runtime kept the first four it had seen shown for good: every frame drawn into the new ones was taken for a picture in other memory and read back from the GPU pixel by pixel. It now keeps the four shown last (`n64rt_gfx_note_framebuffer`). The frame rate, from the log's retrace lines (gfx tasks per 60 retraces), shows it |
| Huge flat triangles across the screen for a few frames on the Wii only, some runs and not others, and "GPU did not finish" reports in `n64rt-log.txt` (Perfect Dark's Carrington Institute after START; every Perfect Dark run on the Wii logged them) | The CPU touched the GPU while it was drawing: (1) the frame or depth buffer read (`GX_PeekZ`, `GX_PeekARGB`) without waiting for the GPU to finish, Perfect Dark's light glare reading depth after a second task in the same frame; (2) a GPU command (`gpu_wait`'s, the mode set-up after the settings menu) sent from a thread other than the drawing one, landing in the middle of a triangle's vertices. Dolphin accepts both. Now every read waits unless nothing was drawn since the GPU was last idle (`gpuSent`), and only the drawing thread sends GPU commands (`read_shown` only waits; `plat_gfx_mode_changed` is applied at the drawing thread's next frame). Any new GX call outside the drawing thread breaks this |
| Flicker on the Wii only, in scenes where the GPU falls behind (Perfect Dark's opening cutscene): the picture jumps between frames or breaks up, but the Wii's own screenshots of the same frames are all whole | A frame was copied into the display buffer the TV was still showing: a finished frame shows from the next retrace on, and with two buffers the following frame's copy went into the other one at once. Every frame now goes into a buffer neither on screen nor due to show next (a third buffer, `free_xfb` in `gfx_gx.c`); screenshots are taken from the finished copy, so they cannot show this, only the TV can |
| Parts of a picture missing for one frame (floor, characters: the background shows through), in Dolphin too, after a slow frame (Tony Hawk's Pro Skater as a run starts) | The game drew two frames with no swap between them: games that show the frame before last swap after drawing the next, and after a slow frame two tasks came back to back. Both went into the GPU's one picture. A task that starts on another frame buffer than the last task's, with nothing copied out since, now ends the last picture first (`n64rt_gfx_frame_unshown`, G_SETCIMG in `gfx_f3dex2.c`). `thps/stage-start` covers it (frame 3712). Only triangles from earlier tasks count: a game may draw into other memory before it sets the frame buffer, and counting that copied every frame out twice (black frames) |
| Commands sent to the GPU from a thread libogc does not know as the GX thread | When the GPU's queue fills, libogc pauses the GX thread (the one that called `GX_Init`) until the GPU catches up; a game thread drawing went on writing over unread commands. Every entry point in `gfx_gx.c` that sends commands makes its thread the GX thread first (`gx_writer`). The log's "GPU queue full" line counts the fills; none seen in a Tony Hawk run on the Wii yet |
| A background the original shows black, the port shows a blurred picture (Perfect Dark's menus) | The game reads its last frame from RAM with the CPU. The port writes no frames to RAM: fill it with `plat_gfx_read_shown` before the game reads it. The reference emulator shows black too unless its video plugin copies frames to RAM: `ref_set=` in game.conf (Glide64's `fb_smart`, `fb_read_always`) |
| A test's poke (an unlock) works in Dolphin and against the original, but not on the Wii (a menu's tracks stayed locked) | The game behaves differently with more controllers (one recomputed its locks every frame with two or more) and the Wii had real ones in the other ports. Wii test runs now leave the ports the script does not use empty; check the log's "controllers present at start" |
| The port reaches a timed event (a voice clip's end, a cutscene) some steps after the original, while everything before matched (Elmo's Number Journey: control handed over 70 steps late) | The reference emulator's CPU is too slow for the game (no `CountPerOp` for it in Mupen64Plus's ROM database, so the default 2): the original drops retraces, its steps fall behind the clock, and what the game times with `osSetTimer`/`osGetTime` comes early in steps. `ref_set=Core[CountPerOp]=1` in game.conf |
| The original shows a screen the port never does, and every later frame comes later in the original ("Expansion Pak Enhanced" before Hybrid Heaven's title) | The reference emulator gives the game 8 MB and the port 4 (the Wii program sits where the Pak's memory would be), and the game checks `osGetMemSize`. Run the original with 4 MB: `ref_rom_set=DisableExtraMem=1` (mupen64plus reads it only from its ROM database; `run-reference.sh` sets it in this ROM's entry of a copy) and `ref_set=Core[R4300Emulator]=1` (its dynamic recompiler ignores the setting: the game's probe still found 8 MB). Check with a `peek` of the game's own flag |
| Part of the original's picture black (the lower half of Harvest Moon 64's farm) while the port's is whole, in a reference made after another game's | A setting one game's `ref_set` needs left in the emulator's shared settings (`toolchain/mupen/run/cfg`). Each reference run now gets a copy of them (`run-reference.sh`); keep every video setting there at -1, the game's default |
| Every sound on the other side from the original's (in a Dolphin audio dump compared with `ref-audio.wav`) | The audio DMA plays each pair right first (Nintendo's DSP code writes RLRL...); the runtime wrote left first. `plat_wii.c` swaps each pair since 2026-12-06 (n64rt-2 has it; n64rt-1 not) |
| 2D screens magnified about 1.6 times sideways, the left part only; 3D looks right (Rugrats: Scavenger Hunt's logos and text) | The game draws 512 wide: it sets a libultra mode and then edits it (width, xScale), which the N64's VI reads at every retrace. `N64RT_VI_SIZE N64RT_VI_SIZE_LIVE` reread the mode at every swap. Not for every game: Turok 2 changes its height between swaps |
| Animations, cutscenes and timed events at 3/4 speed, speech lines starting over each other, in a game that times its steps with osGetTime | The game divides by `osClockRate`, which libultra's osInitialize scales by 3/4 (the CPU counter's rate). A game whose data is an image of the ROM keeps 62.5 MHz: scale it at boot (Rugrats, `D_80056040`). Compare the value with a `peek` in both runs |
| Stores to address 0 or garbage pointers in code with `__asm__("" : "=r"(a) : "0"(b))` | That statement is `a = b` in disguise. `unpin.py` dropped it until 2026-12-11; it now keeps empty asm with portable constraints |
| A function called with no arguments that uses some (`f()` in the decomp, `f(o, i)` meant) | The N64 build relied on the caller's own arguments still being in a0/a1. Pass them under `TARGET_WII` (Rugrats, check_table_entry_ce08; Elmo's Letter Adventure's music driver, found by `static_checks.py`'s `dropped-arg`) |
| A level all grey, nearly every triangle culled; the projection matrix all zeros in a `N64RT_DL_TRACE` (Elmo's Letter Adventure) | Calls through a cast that passes floats as integer bits, as MIPS o32 does for a float after an integer: `((s32 (*)(s32, s32, s32, f32))guPerspectiveF)(m, n, 0x42200000, ...)`. The PowerPC reads float arguments from float registers. `wii/tools/cast_calls.py` (index the definitions once, rewrite each file's copy) calls with the definition's types and converts the bits, also for `(T (*)())` casts and declarations with no parameters. Declarations that disagree with the definition: `wii/bt2/gen_float_wrappers.py` |
| Characters drawn flat or not at all, their shadows drawn; a model matrix with zero rows in a `N64RT_DL_TRACE` (Elmo's Letter Adventure) | A struct passed by value (a `Vec3`) to a function that takes its words as separate integers or floats: o32 passes the struct's words as arguments, the PowerPC a pointer to a copy. `cast_calls.py` lays such arguments out as o32's argument words |
| A camera, path or object set up with wrong values from locals `spXX` (Elmo's Letter Adventure's camera pitch and camera zones) | The code passes `&sp38` for a vector declared as separate locals `sp38`, `sp3C`, `sp40`: neighbours in the MIPS frame, anywhere on the PowerPC. `wii/tools/sp_frame.py` puts each such function's `spXX` locals into one buffer at their offsets. Find it by logging the value where it is made and comparing with a `peek` of the original |
| A null message on a game queue right after a controller read; the game reads it as a pointer (Elmo's Letter Adventure) | The game gives the SI event the same queue it passes to `osContStartReadData`, and the runtime sent both its completion message and the event. `N64RT_CONT_EVENT_ONLY` sends only the event when the queues are the same |
| Fire, flashes or other sprites missing altogether, though the game draws them | `gSPModifyVertex` with `G_MWO_POINT_XYSCREEN` (vertices at one point, moved to the sprite's corners on the screen): ignored until 2026-12-25. The log says "vertex moved on the screen" when a game uses it |
| Smoke or dust drawn over what stands in front of it | rectangles with one depth each (`G_ZS_PRIM` and `gDPSetPrimDepth`), drawn without a depth test until 2026-12-25. The log says "primitive depth" when a game uses it |
| Feet, wheels or a board gone while a figure stands on the ground, there again in the air (Tony Hawk's Pro Skater, 2026-12-30) | A shadow drawn at one fixed depth (`G_ZS_PRIM`), then a clear sheet that puts the ground's depth back with `Z_UPD` but no `Z_CMP`: GX does not write depth with the test off, so it has to be a test every pixel passes (`GX_ALWAYS`). The log says "depth written without a test" when a game does this |
| A shadow darker where it lies over itself, the original's even | The same fixed depth, worked out corner by corner, differs in the last bit, and the second layer passes the test. The runtime gives such a draw a depth range of no size (`depth_range`, gfx_gx.c) |
| A crash, a frozen settings menu or odd colours after changing the video output (every game, builds of 2026-12-25 to 29) | One frame drawn for the old mode with the new one's sizes, and a texture copy to address 0. `gfxMode` is the mode the GPU is set up for; `wii_rmode` the one asked for. `video-modes` (Tony Hawk) goes through all six changes |
| Menu text and icons grey and dim where the original has colours (Elmo's Letter Adventure), or small pictures all but invisible (Banjo's egg and feather counters, too small to show in the scores) | I4 or I8 tiles, or 4-bit ones marked RGBA, drawn with TLUT mode on: the RDP reads every 4- and 8-bit texel as a palette index then, whatever the tile's format. The runtime does so for every game since 2026-12-25 (n64rt-3 and older: only with `N64RT_TLUT_ANY_FORMAT`) |
| A crash writing to a tiny address (DAR 0x3) on the Wii only, in a callback; Dolphin (not strict) runs on | A function passed as a typedef'd callback declares float parameters as integers (or the reverse): MIPS passed both in the same slots, the PowerPC passes floats in FPRs, so later parameters come from the wrong registers. static_checks `callback-type` |
| Sound effects silent while music plays | A call through the game's own declaration of a libultra function with an integer where the library takes a float (Turok 2's `alSndpSetPitch(sndp, s32)`: pitch read from f1). static_checks `param-type` compares against libultra's `PR/*.h` prototypes |
| No sound at all; the mixer logs 0 voices; the game's audio thread made one or two frames and stopped | The game's audio manager waits for the audio interface's interrupt (`osSetEventMesg(OS_EVENT_AI, ...)`), which the runtime did not post (Turok 2; `N64RT_AI_FIFO_STATUS` games now get it as buffers play) |
| Samples decode to noise or silence, the voices start on time | Wave table bases are offsets from a ROM address the game's own DMA routine adds (Turok 2's `gAudioRomBase`): `N64RT_SAMPLE_BASE=<variable>` |
| The game freezes after some minutes on a Wii (hang report: every thread waiting, the frame loop on its frame message), never in Dolphin | `osSetIntMask` / `__osDisableInt` did nothing: the game's threads are platform threads switched on interrupts, and a list two threads edit (Goemon's scheduler clients) lost an entry. They now turn interrupts off |
| "GPU did not finish" on the Wii, now and then, never in Dolphin; the FIFO read to its end and the command processor not idle, or stopped in the middle of an ordinary draw | Two threads wrote GPU commands at once: the platform's thread at a retrace (copying a finished frame, or a test screenshot's wait) preempted a game thread in the middle of a triangle. The retrace now puts its copy off while a game thread draws a task (`plat_gfx_busy`; the stats line counts these), and a test screenshot waits for its copy's sync token by reading the token register, sending nothing |
| Every compressed file loads as garbage: pointers relocated to addresses like 0x7F1AAED0 (Hot Wheels Turbo Racing's models, 2026-12-19) | An unsequenced expression the original's compiler ordered one way and GCC another: `*out++ = *(out - (distance + 1))` in the LZ decoder (the original moves `out` first, so it copies `distance` bytes back, not `distance + 1`). Compile the decomp with `-Wsequence-point -fsyntax-only` and read every warning; for each that matters, read the original's code and write the order out under `TARGET_WII`. Most are harmless (`x = x = y`, an argument assigned and read in a later argument, which GCC sets first); a sweep of every decomp on 2026-12-19 found three that were not: the LZ decoder and Hot Wheels' kerning calls `Font_GetKerning(0, *s++, *s)`, and Hybrid Heaven's `mode = mode++` |
| Everything drawn at twice its size, offset down and right (Hot Wheels Turbo Racing's first screen) | The game sets a 640 x 480 mode (`OS_VI_NTSC_HPF1`, `HAF1`) from `osViModeTable`, and the runtime's own table is empty: the frame was taken as 320 x 240. Build libultra's table (`toolchain/ultralib/src/io/vitbl.c`) into the game and define `N64RT_VI_SIZE` |
| A game at a tenth of its speed, each frame "display list stopped after 4000000 commands" with millions "F3DEX1 skipped" (Hybrid Heaven after its logo) | The microcode taken for F3DEX 1.x when it is F3DEX2: the decomp's name (`gspF3DEX_fifoTextStart`) said F3DEX, the ROM's string says "F3DEX fifo 2.06" (version 2 is F3DEX2). F3DEX2's end of list (0xDF) means nothing to F3DEX 1.x, so the lists never end. Read the version strings (`strings -n 8 <rom> \| grep 'RSP Gfx'`) before naming a microcode |
| A menu that never answers a button, though the button reaches the game's pad data (a `peek` of `nuContData` shows it); Hot Wheels Turbo Racing's first notice | A call through a function pointer with fewer arguments than the function it is set to: `sysInputIsKeyHeld(pad)`, set to `Input_IsKeyHeld(pad, key)`. On the N64 the key was still in a1 from the caller's own argument. static_checks' arg-count reports these calls now (pointers declared at file scope, set with `p = f;` or `p = &f;`); check the original's registers at the call |
| Dolphin warns "Invalid instruction" (the JIT; Dolphin's cached interpreter, `N64RT_DOLPHIN_ARGS="-C Dolphin.Core.CPUCore=5"`, says "Unknown instruction ... at PC = <N64 address>") when the game moves to a new stage, in a game with overlays in shared slots (Hybrid Heaven, title to demo) | The overlay's function at that address got no branch: the decomp links with `-z muldefs`, which keeps one symbol per name, so an overlay function whose name another overlay also defines is missing from the N64 symbol table (file 25's `func_801BF1A0`; 13 in all). `gen_syms.py` now takes such a `func_XXXXXXXX`'s address from its name. logcheck.py reports Dolphin's CPU errors now; before, the run was "log clean" |
| Effects, timers or AI going wild at the first frame of a level, every slot of a table alive with the same huge value (Hot Wheels Turbo Racing: eight explosions drawn with null textures from the first race frame) | The game keeps `osGetTime` in signed 32-bit milliseconds. The runtime's clock counted from the Wii's real-time clock (years since 2000), past 2^31 ms; a time step came out negative, and `if (dt >= timer) free` turned into `timer -= dt`. `plat_time` counts from the start of `main` since 2026-12-19, as the N64's does from power-on |
| A game timed in milliseconds runs behind the original at the same frame, a fixed amount after one moment (Hot Wheels' race 0.2 s behind after its countdown); the original's own timer runs about 4% fast against its frames | Two things. The reference's frames are 3.8% longer than the console's (mupen64plus times them in video clock cycles): count the script's frames by the game's time (`sync <frame> <symbol> ms`, step 4), or run the port's clock at the reference's rate (`refclock`, step 4). And a single slow frame on the port: games that cap a frame's time step (Hot Wheels at 100 ms) lose the rest. Find it with `N64RT_PROFILE` and `N64RT_PROFILE_EVERY=20` (`RT_EXTRA`), whose reports include where the main loop waits; Hot Wheels' was the texture cache freeing textures one by one, each waiting for the GPU (fixed 2026-12-19) |
| A demo's cuts come a growing number of frames later in the port while each picture matches (Hybrid Heaven: its opening static 10 frames longer, the next cut 16 frames later) | The demo runs by real time (`osGetTime` against each cut's time), and the port draws more frames a second than the original: the same moment, a later frame. Not a fault. Check the timeline code reads the clock, compare the pictures around the cut, not at one frame; `sync ... ms` aligns them only where the game keeps its time in a variable |
| A flat-coloured overlay flickering from dark to bright frame by frame where the original holds a steady shade (Hybrid Heaven's pale flash before its demo) | The colour combiner's NOISE input: per-pixel random on the RDP, so the screen averages out. The runtime gave the whole draw one random grey; an untextured draw now samples a random texture over the screen, moved each draw (`noise_bind`, gfx_gx.c). A textured draw still gets one grey per draw (its texture map is taken). The reference's Glide64mk2 does not draw per-pixel noise either (Hybrid Heaven: flat colour, or nothing), so such frames differ from that reference whatever the port does: compare with `REF_GFX=angrylion` (step 4, "Accurate reference"). The RDP's noise has 8 levels, a quarter of the pixels black and a quarter white once clamped, not an even spread (`noiseLevels`) |
| A game stops at its first screens in Dolphin, the log clean, the picture black or old (Donald Duck's "no Controller Pak" notice) | The game paints those screens straight into the frame buffer, with no display list, and waits for a button. Build with `N64RT_CPU_FRAMES` and call `n64rt_show_memory_frame` where the game writes its cache back after painting (`wii/ddgq/ddgq_stubs.c`, `ddgq_painted`); leave out the files that write the cache back for the RSP |
| Characters as giant triangles over the whole picture, the level right (Donald Duck) | `gSPForceMatrix`: the finished matrix is sent by itself, the scale only in there. With F3DEX 1 it is four moves (0x9E, 98, 9A, 9C), which the log counted as "F3DEX1 skipped"; handled since 2026-12-28 |
| Reads far outside the ROM from an `if (symbol)` the link sets to 0 (Donald Duck's `gProgramCompressed`) | GCC takes a symbol's address for never null and drops the test: `-fno-delete-null-pointer-checks` |
| A recorded demo plays too fast, the rest of the game at the right speed (Donald Duck) | The demo holds each step's length and replays it without waiting, as the N64 was the slower one. Make each step last its recorded time (`ddgq_wait_step`). Then look for what else counts pictures and not time: `grep` the frame counters |
| A level's sky or background in another colour than the original's (Donald Duck) | Look at the original with `REF_GFX=angrylion` first: Glide64 draws rectangles without their fog. There the port was right |
| "Game logic stopped", and the report's "busy threads seen in the last second" lists one thread at a single pc inside a small runtime helper (Hybrid Heaven after the logo, `hh_sqrtf`, 2026-12-19) | The helper stands in for a libc name (`gen_syms.py` WII_NAMES: the game's `sqrtf` is `hh_sqrtf`), and GCC compiled its body into a call to that same name (`(float)sqrt(x)` becomes `sqrtf(x)`): a branch to itself. Disassemble the helper; keep GCC from emitting the name (a `volatile double` between `sqrt` and the cast). The busy-thread list (`n64rt_sample_threads`, sampled each retrace for the last second) tells a thread stuck in one place from one looping through several |
| "Game logic stopped" (the hang report): one thread "running or waiting elsewhere" in a loop that polls for a result (`while (poll() == -1) {}`), and the thread that would produce it "waiting to receive" from a queue that holds messages (woken, never run). Snowboard Kids 2's `fps60-race-1p` under fast-forward, Wii and Dolphin alike, 2026-12-14 | The runtime maps the N64's thread priorities onto fewer Wii ones (`map_pri`, `shim_libultra.c`): N64 priorities 2 and 3 are both Wii priority 11, and the Wii does not share the CPU between threads of one priority, so the polling thread (2) keeps the CPU the N64 would have given the other (3). Fix in the game: `plat_sleep_us(200)` in the loop under `TARGET_WII` (Snowboard Kids 2's EEPROM, Controller Pak and Rumble Pak waits). Timing decides whether it shows, so look for such loops in every port |
| "GPU did not finish" on the Wii in bursts a few frames apart, in some games and never in others; or large flat stray triangles on the Wii only (Perfect Dark's opening); Dolphin clean. The report's FIFO base is in MEM2 (0x9...) | Two things, both fixed 2026-12-11 (`gfx_gx.c`, `gx_setup`/`plat_gfx_init`): the FIFO was cleared through the CPU's cache and not flushed, so after each lock-up's reset the cleared lines were written back over new commands; and the FIFO came from the heap, in MEM2 for games whose N64 memory takes MEM1, and only those games locked up. It is now a static array (MEM1) and flushed. The report's "FIFO check" line parses the commands since the last finished frame: "no command at +N" means the stream was damaged in memory. Confirmed on the Wii 2026-12-12: 72 tests over 9 games, no lock-up and no stray triangles |
| A Wii test's `test-run.log` comes back empty | The file was flushed but never closed, and the directory entry keeps size 0 until a sync: the runtime now syncs at each flush and closes it on quitting |
| Something built from a picture of the screen is black (Banjo-Kazooie's falling jigsaw pieces into a world: their faces are cut from the framebuffer by `model_copyFramebufferToTextures`) | Same cause: the game copies its frame from RAM into textures. Fill the framebuffers with `plat_gfx_read_shown` while the frame on screen is still the one the game means (Banjo: before it stops drawing the world). Find such code by `gFramebuffer`/`osViGetCurrentFramebuffer` reads outside the VI code |
| A split-screen view white or a near-white rectangle over it (Perfect Dark, second player) | A depth-buffer clear taken for a colour fill: the game's depth image does not start where the cleared image does. Handled in `gfx_f3dex2.c` (`fill_rect`) |
| Shiny objects flat or dark, metal surfaces missing (Perfect Dark's guns) | Environment mapping: G_TEXTURE_GEN makes texture coordinates from the normals and gSPLookAt. Handled in `gfx_f3dex2.c` (`load_vertices`) |
| A loop that never ends, or a test that always passes, on an enum | IDO makes every enum int; GCC makes an enum with no negative member unsigned, so `for (s = LAST; s >= FIRST; s--)` with FIRST = 0, and `x < 0`, go wrong. A script that makes every enum int (between the preprocessor and GCC); clang's `-Wtautological-unsigned-enum-zero-compare` finds some of the tests |
| Text with garbage or invalid reads in a printf | A `va_list` parameter passed on by address (`&args`): on the PowerPC va_list is an array, so that points at a pointer. Copy it (`va_copy`) |
| A crash on returning from a function, the stack overwritten with data | A buffer on the stack smaller than what the code writes there; the N64 frame happened to have room (a decompressor building its tables after the pointer it is given). Test builds log the exception and the faulting thread |
| A hang: one thread "running", the rest waiting normally | A busy loop or a loop that never ends. The hang report prints where each game thread last stopped (saved PC and LR): `powerpc-eabi-addr2line -f -i -e <elf>` on them |
| A hang with one game thread "running" and its PC on a branch to itself (BattleTanx's start-up) | A wait on a flag another thread changes, `while (flag != 0) {}`, with no call in the loop: KMC GCC reloaded the variable, GCC reads it once. Read it through a `volatile` pointer in the patch. To find them all: a `b`/`bc` to its own address in `powerpc-eabi-objdump -d` of the game's functions |
| Rectangles or colours with random values (BattleTanx's blue and green screens) | A function that takes the address of one parameter and reads the next ones as an array (`colors = &red; colors[1]`): consecutive stack slots in the MIPS calling convention, registers on the PowerPC. Use the named parameters in the patch |
| Objects all on one line or at the origin, a level missing (BattleTanx's level objects) | A float passed where the definition takes an integer (or the reverse): MIPS o32 passes a float after an integer argument in an integer register, so the decomp's declarations disagree and still match; the PowerPC passes floats in float registers. Compare each function's declarations across files; convert in a wrapper (`wii/bt2/gen_float_wrappers.py`; it also reads functions that return a pointer to an array, `f32 (*f(...))[4]`, which it once skipped: Tony Hawk's Pro Skater's rotations took garbage angles and objects spun about tilted axes). Give it every source file, C++ ones too, and check it sees definitions written `extern "C"`: it once skipped both, and Tony Hawk's two-player cameras passed their field of view as integers. A decomp that calls functions by their address name (`func_801C4908` for `objTurnToPoint2`) needs `--aliases` with the N64 build's `readelf -s` output: matched by name only, Hybrid Heaven's save point turned the hero toward garbage and the save never came. Until 2026-12-27 the tool did not read old-style (K&R) definitions or names the symbol table marks OBJECT: Hybrid Heaven's test for "is the player near" took its distance as an integer, so nobody could be talked to and no panel or sign answered |
| A coloured outline round cut-out textures (Elmo's hedges: blue against the sky) that the original has faintly or not at all | Texture-edge modes (`CVG_X_ALPHA`): the N64 mixes the edge with what is behind it by its coverage; the runtime drew it solid. `-DN64RT_EDGE_BLEND` in the game's `RT_DEFS`. Check against `REF_GFX=angrylion`, not Glide64 |
| Holes in leaves or thin branches the original draws whole (Scooby-Doo's palms and firs) | Cut-out textures with soft edges: the RDP draws a texture-edge pixel from an alpha of 32, the runtime from 128. `-DN64RT_EDGE_REF=32` in the Makefile; judge it against angrylion (`ref_gfx`), with `fullres` |
| Text thin and broken in the test screenshots only (Scooby-Doo, 480 wide) | The screenshots are samples of 320 by 240: a script line `fullres` dumps the whole picture |
| The same place reached, but things placed by chance differ, although the test fixes the seed | The port's side of the fixed seed is not in the test build: a file that depends on `N64RT_SCREENSHOTS` must be compiled per variant with `$(WII_EXTRA)` (`rt$(VARIANT)/`, `wii/scooby/Makefile`). `peek` the seed on both sides at the first frame that differs |
| Controls feel a step late in a game with 60 steps a second | The runtime samples the controllers at every second retrace (Harvest Moon 64 needs that), and a test's presses and peeks go with them: in a test the walking scenes then differ while everything else agrees (Donald Duck). `-DN64RT_PADS_EVERY_RETRACE` in the game's `WII_CFLAGS` |
| One flat (2D) element missing, the rest of the screen right (Hybrid Heaven's gauge); in a `N64RT_DL_TRACE` its projection matrix is all zeros and every vertex's `clip` is 0 | The same float-as-integer mistake on a library call: `guOrtho` called by its address name, declared with integers. The wrappers only cover functions with a body in the game's sources. Declare it with floats under `TARGET_WII` (the fields that hold the values too); gen_float_wrappers.py `--aliases` stops on these |
| A jump to an address that is no code, from a routine pointer in an object just created; the object's settings are PowerPC instructions (Hybrid Heaven's fight demo) | With overlays: the decomp wrote a data address as another overlay's function name plus an offset (`obj049WaitCueCamLine208 + 0xDC`), or called one overlay's function by the name of another's at the same address. Both match on the N64, where only the number counts. Look for relocations against functions with an offset (`readelf -r` on the objects) and use the N64 address (`wii/hh/hh_fix.py`). A log line in the function that creates objects, with the descriptor and the callers, names the place in one run |
| Seconds of slowdown in the busiest scenes, single frames with 10-20 times the usual commands (`-DN64RT_STATS_EVERY=1` logs each frame), "display lists nested deeper" and "a task completion waits for room in a full queue" in the log (BattleTanx, four players) | The game's buffer for a frame's display list is full and the list runs on into the next buffer, here the list that starts the frame, so the frame is drawn again inside itself. The N64 had the same limit and was too slow to reach it. Give the buffers more room in the port (`#ifdef TARGET_WII`, where the game sets their addresses) |
| A subsystem that never acts (BattleTanx's AI tanks stood still, never fired), or memory overwritten far from any obvious write | A u8/s8/u16/s16 parameter that callers declare as 32 bits and pass a larger value (a key such as 0x1002 for index 2): the MIPS callee masked it, GCC on the Wii trusts the caller to have narrowed it. `static_checks.py` (param-type) lists calls with constants that do not fit; mask in the definition under TARGET_WII |
| Hangs or garbage only on the real Wii, at boot or at random, while every Dolphin run is clean (a game waited for ever for its first controller read) | Memory the game expects zeroed that nothing clears. Dolphin starts with RAM zeroed, a Wii with whatever the launcher left. The runtime clears all of the N64 RAM below the program except the loaded ranges (gen_layout.py writes the list into `build/layout.c`); a game linked without gen_layout needs the same. Before this, variables the decomp only names by address (PROVIDE, no C definition) were never cleared |
| A value that is right in the original and 0 or garbage in the port, coming from a function with no `return` | The original left the value in v0 from a call just before. GCC usually turns a final call into a tail call (same result) but not always; an empty function returns its first argument. `static_checks.py` (no-return); return the value under TARGET_WII |
| A room change, scene exit or fight that never happens after a skip or a load; the game keeps drawing and taking input (Hybrid Heaven: the intro skipped with START froze on its last picture, a Battle Mode creature never engaged) | A busy flag left set because GCC reordered stores to one address under two names. `static_checks.py` (two-names). To find the flag: peek the room-change function's guards on both sides (`peek`), then log the flag's writers |
| Menu text or names missing while the menu itself works (Hybrid Heaven's battle moves: no UPPER R PUNCH...), invalid reads of 0 or of text like 0x5f454e44 ("_END") | An overlay's variable whose name another overlay in the same slot defines as read-only data (file 99's string D_8038CD70, file 57's punch count): the port linked the name to the string's Wii copy, so the menu read the list after it from Wii memory. Hybrid Heaven's gen_syms.py now places such read-only data at its N64 address whenever another object uses the name |
| Moving objects of a level that differ from the original's a little or stand still, or an object id past the end of the level's list (Tony Hawk's Roswell: number 1000 of 324, an invalid read at 0) | The script runner called its command handler through a virtual table without the command word: the handler ran whatever the register held. `wii/tools/ptrcall_check.py` lists these |
| A move or hit that never takes effect, invalid reads at a small address in the callee (Hybrid Heaven: Step never failed, `battleSetHitReaction` read 0x3E) | A call with fewer arguments than the callee reads, marked harmless in an earlier review. Re-check reviewed arg-count entries against the callee's body: does it read the missing parameter? (argregs.py `--callers` says what the original passed) |
| "Controller Pak is not connected" (or "no note") although the runtime has a pak image and `osPfsInitPak` succeeds (Hybrid Heaven's Game Start) | Only part of libultra's pak file system is built: the rest (`osPfsFindFile`, `osPfsReadWriteFile`, `osPfsAllocateFile`...) falls to the runtime's weak stand-ins, which answer "no pak". Build all the `pfs*` units the game links (`nm` the ELF: they must be `T`, not `W`) |
| Typed text that keeps only the last letter ("AB" becomes "B"; Hot Wheels Turbo Racing's name entry) | A buffer declared as one byte (`extern u8 gKeyboardText;`) and used as a string: GCC folds `strlen(&gKeyboardText)` to 0. `-fno-builtin-strlen` for the game code, or the real size under `TARGET_WII` |
| A save the port wrote, taken from Dolphin's SD card image after a test, fails its checksum or differs from the original's in its last bytes (Hot Wheels' backup copy, 2026-12-22) | Not the port: Dolphin is killed at the end of a test and keeps the last write to `WiiSD.raw` in its own buffer. The log's PAKDUMP lines (test builds with a pak; `run-tests.sh` rebuilds the pak from them) show what was written |
| A model in the wrong colours, e.g. a team-coloured tank yellow instead of grey (BattleTanx) | CI4 textures pick one of 16 palettes by the tile's palette number, and each LOADTLUT writes only its own range of TMEM. A game may load palettes once and pick one later (team colours). The runtime keeps TMEM's palette half (`g.tlut`); a texture's colours come from there, not from the address of the last LOADTLUT |
| A textured effect drawn as a plain white or flat-coloured quad (Tony Hawk's Pro Skater's spray off the board) | A later TMEM load overlapping the end of an earlier one: the RDP keeps the earlier load's words below the new one. The runtime once dropped the whole earlier load. Handled in `gfx_f3dex2.c` (`cmd_load`); `RT_EXTRA=-DN64RT_DL_TRACE=<frame>` shows the loads and tiles of a draw |
| The game freezes in its music player as a level loads (the log's busy threads in `__CSPVoiceHandler` and `alEvtqNextEvent`) | libaudio drops an event silently when the player's queue is full, and the event that keeps the player going (`AL_SEQP_API_EVT`) is one like any other: once it is lost and the queue runs empty, the handler goes round for ever. The N64 has the same limit but reads its ROM in microseconds; here the audio thread can be held up for a few frames while the game goes on posting (Diddy Kong Racing: 17 volume and pan messages an update into a queue of 50). `dkr/decomp-wii.patch` (`event.c`, `csplayer.c`): a full queue gives up a message that a later one replaces, an empty one starts the player again |
| A flag that is never set or always reads 0 (a collected item not remembered, a message played again after loading) although the code that sets it runs | A shift count past 31. MIPS uses its low five bits (`1 << 34` is `1 << 2`), the PowerPC six, so 32 to 63 give 0. It shows in no screenshot: found by comparing the save's bytes with the original's. `wii/tools/shift_count.py --list <file>` lists a file's variable counts; in the game's compile rule, before the preprocessor, it masks them (every game has it since 2026-12-24; a new one's Makefile too) |
| "The game stopped responding" after ten seconds although the picture still moves (a pause menu) | The freeze detector (`stall_watchdog`, plat_wii.c) watches the test clock (`TICK_ADDR`), which some games stop while paused (Banjo-Kazooie). Since 2026-12-24 a new frame on the screen counts as progress too. A test that opens the pause menu should stay there over ten seconds: name the game's play test in game.conf (`pausetest=<test>`) and `wii/tools/gen_pause.py <game>` writes `pause-long` from it |
| The whole picture black but for the last row and column, the game running on (Banjo-Kazooie whenever its camera is underwater) | A full-screen rectangle with a blend the runtime did not know, drawn solid: the fog colour by the fog's own alpha (`G_BL_CLR_FOG`, `G_BL_A_FOG`), which it now draws. The log names any other ("blend not known, drawn solid"). The one row and column left over show that the scene itself was drawn |
| One kind of scene black, or filled with noise that changes with what ran before, its HUD right; the triangle counts in the log normal (Goemon's diving stages) | The game loads textures out of the frame buffer it is drawing into, to lay the picture back over itself in waves; on the Wii that picture is only in the GPU. The runtime has the GPU copy it to a texture (`plat_gfx_screen_tex`; the log says "the picture drawn so far is read as a texture"). Textures out of the frame before (an afterimage) need `-DN64RT_LAST_PICTURE` in the game's `RT_DEFS`; the log line "a texture out of a frame buffer shown before" tells that a game does it. Not on by default: some games put pictures of their own there |
| A colour bleeding from one part of a model into the next, where the original has a sharp edge (Snowboard Kids 2's red start line runs out over the snow) | Triangles drawn with `G_SHADING_SMOOTH` off: the N64 gives the whole triangle the colour of its first-named vertex, and the runtime blended all three until 2026-12-24 (`draw_triangle`, gfx_f3dex2.c; the log counts "triangles shaded flat"). Glide64mk2 blends them as well, so the comparison looks fine: check with `REF_GFX=angrylion` |
| Tests of several games suddenly say "put your ROM at ...", or "ROM read out of range" at boot | The test SD card folder was left half written: Dolphin unpacks its card over `WiiSDSync` when a program ends by itself, and was killed in the middle. `run-headless.sh` puts the old folder (`WiiSDSync.xxx`) back since 2026-12-24 |
| Light glare or lens flares gone in a game that reads depth back (`plat_gfx_peek_depth`), after the log line "depth cleared in the middle of a frame" | The game clears the depth within the frame (Perfect Dark, before the gun), so at the end of the task there is nothing left to read. Define `n64rt_gfx_depth_clearing` in the game's stubs and read there |
| Music or a steady note much louder or softer than the original's, the rest level (`audio.txt`; an average spectrum shows one peak off) | The game sets its own reverb (`AL_FX_CUSTOM` with `params`), whose delays strengthen or cancel single notes. The runtime plays it by itself since 2026-12-29 when the game hands it to `alInit`; a game whose `alInit` is not the runtime's, or that changes it later, passes it on: `n64rt_audio_fx_load(params)`, `n64rt_audio_fx_type(type)`, `n64rt_audio_fx_param(id, value)`. The log names what is played: "n64rt audio: reverb of 6 sections, 4800 samples" |
| Music too fast, with clicks, and every sound late; the match in `audio.txt` 0.2 to 0.4 everywhere; the log says "heard after 370 ms, 80 buffers dropped" (both Elmo games, 2026-12-29) | More sound is mixed than played. The game makes buffers longer than a retrace and leaves one out when the audio interface says it is full (`osAiGetStatus`, bit 31), which the runtime never did. It does now (`ai_full` in `ai_fifo.h`). Find such faults with `wii/tools/notecompare.py <ref-audio.wav> <port-audio.wav>`: which notes are in both, wherever they are in time. A sound game gives 0.9 or more, and is heard after 50 ms or less |
| One kind of sound missing (voices, a jingle), the rest fine | The log's "silent sound" lines say why the mixer skipped one: no voice free, samples not in the ROM, or a kind it does not know. Turok 2's speech is Acclaim's own format, unpacked by the game while it plays: `-DN64RT_STREAM_NEXT=<the game's function that gives the next block>` and `-DN64RT_STREAM_LEN=<its samples>` |
| Music a few percent slow with short gaps: in `audio.txt` the loudness agrees, the match stays at 0.3 to 0.7 and the offset grows; a test build's log says "n64rt audio: 21 gaps in the last 250 blocks, 8000 of 128000 samples" | The game sizes each sound buffer by `osAiGetLength`, and has to get the N64's answer: what is left of the buffer playing now, sample by sample, without the one waiting behind it (`wii/n64rt/ai_fifo.h`, since 2026-12-29). Before that the answer was all that was queued, in steps of the Wii's output blocks: most games ran 1 to 6% short (Hybrid Heaven, Goemon, Diddy Kong Racing the most). One or two gaps where a level loads are normal. Screenshots, `fullres` ones above all, make gaps of their own: judge the sound with a copy of the test that has one `shot`, at its end. To measure the tempo, `peek` the music's own clock and the game's retrace counter on both sides |
| Gaps in the sound on the Wii only, in every 4 seconds of play, with four players or in 240p (2026-12-30) | See how the game sizes its buffers. It may make a longer one once and no other until all is well again (Global Assault: `func_800FF8C4`), make sound until the interface is full, which the runtime's reserve has to know of (Turok 2: `N64RT_AI_FIFO_STATUS`), or make the same number of samples each tick whatever the refresh rate: 59.94 Hz in 480i, 59.83 in 240p. Tiny gaps of a few samples at a steady rate are the last kind: samples a tick times ticks a second against the rate played (Perfect Dark: 22,016 against 22,020; played at 22,000 there) |
| The whole sound too quiet: "loudness differs" in `audio.txt`, "rms port" at 0.3 to 0.8 of "rms orig" over many windows, though the match is good | Read the game's own `env.c` or `n_env.c`. Libultra squares a voice's volume (`(v * v) >> 15`); Rare's takes it as it is (`(v + v) / 2`; Banjo-Kazooie, Diddy Kong Racing): `-DN64RT_LINEAR_VOLUME` in the Makefile's `RT_DEFS`. Then its reverb (the row on reverbs above; for `n_audio` `-DN64RT_FX_CHUNK=184`): a stand-in is softer and duller. Both made these two games 1.03 and 1.04 times the original's level, from 0.73 and 0.60 |
| A callee's argument null or garbage although the caller's is valid (Global Assault's AI) | A local smaller than what a callee writes into it (a pointer given a whole struct, a 4-byte M2C_UNK given a vector), or an array reached past another's end: the N64 frame had room, the PowerPC's saved registers sit there. Build with GCC's stack protector (Global Assault: `make STACKCHECK=1`, `__stack_chk_fail` logging a back chain) to find the function |
| Thousands of invalid accesses at small offsets (0x488, 0x2a04: struct fields) from code that reads a global pointer through a base register; the frames still draw but nothing moves | A callee wrote past a local it was given and zeroed the caller's saved registers (the base register became 0). In the disassembly the base comes from a callee-saved register (`lis r31`); look at what the function calls in between. Seen: a clear of 16 words on a 4-word record |
| Animated characters invisible (their shadows drawn), or invalid reads and a crash in model drawing right after boot (Banjo-Kazooie) | A local `f32 sp88[3]` given to a function that writes a 3x3 matrix (`animMtxList_setBoned` → `func_80345274`): the extra floats overwrote the caller's saved registers. A stack-protector build hid it (other frame layout) and, left in the build directory, mixed objects of both kinds. To find the call: store r14-r31 (`stmw`) before and after each call in the suspect loop and log any change. Stack-check builds now use their own directory and names (`build-stackcheck/`, `<game>-wii-stackcheck.elf`) |
| A function called with fewer arguments than it takes (`func_X()`) | The original left them in $a0/$a1. Check the caller in the ROM (mips-linux-gnu-objdump of its bytes) for what the registers hold; usually the caller's own arguments, so callers declared (void) must take and forward them |
| Invalid reads at 0xB0xxxxxx (BattleTanx's audio) | Cartridge ROM addressed through the PI bus (KSEG1 0xB0000000 or physical 0x10000000) where the runtime expects a ROM offset; the synthesizer's `sample_ptr` maps both |
| A crash on the Wii at an address that is a small number (3 + an item's number, 0x2006), where Dolphin goes on; or a point, angle or picture made from junk | A number, or three floats, passed to a function that takes a struct by value (the declaration or a cast says otherwise than the definition). On MIPS the registers are the same; the PowerPC passes such a struct by address. `wii/bt2/gen_float_wrappers.py` stops the build at a declaration like that; for casts compile with `-Wcast-function-type`. Give the function what it takes under `TARGET_WII` |
| A ray, distance or move that starts from the right x and a wrong y and z | `(Vec3f *) &x` of a function's parameters x, y, z: neighbours in the MIPS caller's frame, and GCC stores only the one whose address is taken. Fill a local vector first (Goemon's Great Adventure, `vramCheck`) |
| Lit models darker than the original, or a loop that stops after its first pass (Global Assault's intro had no directional lights) | A struct that ends in a one-element array used for more (`AreaLight areas[1]`, one per level area): GCC knows the declared object's size, takes the loop over it to run at most once and drops the rest, the call after the loop included. KMC GCC did not. Every game is built with `-fno-aggressive-loop-optimizations` (since 2026-12-05; Harvest Moon 64 and Snowboard Kids 1 and 2 only since 2026-12-26: Harvest Moon had lost every purchase of seeds and tools to it; static_checks.py's `loop-option` insists on it now); `wii/tools/objdiff.py` lists the functions it changes (build once with and once without). `RT_EXTRA=-DN64RT_DL_TRACE=<frame>` and peeks of the display lists on both sides found this one |
| Now and then a level's first pictures in wrong colours or full of junk, with "unhandled display list command" in the log, on one build always and on the next never (Perfect Dark's Air Force One, 2026-12-26) | The runtime copied a finished picture back into its frame buffer when a texture was read from there, one level later: the memory was the new level's by then. It depended on which of the two buffers was shown last. Only a picture the GPU still has is copied now. To find who wrote junk: a ring of the last commands walked, dumped at the first bad one, and what the junk looks like (`09551157 01131157`: 16-bit pixels) |
| Heap corruption (invalid reads in the game's allocator) soon after a frame is drawn into memory and read back | The read-back wrote more lines than the frame buffer has (Turok 2: 392 lines, from its VI mode, into a 360-line buffer). The runtime now stops at the display task's lowest scissor edge (`gfx_f3dex2.c`, `read_back_if_offscreen`); the log line gives the lines read back |
| The picture squashed or stretched vertically, everything else right (Turok 2) | The game builds its VI registers from `osViModeTable`, which the runtime leaves empty, so `N64RT_VI_SIZE` reads a meaningless y scale. Have the game report the size it asked for (`n64rt_gfx_vi_size`, wii/turok2/decomp-wii.patch) |
| A boot screen held far longer than in the original, then everything after it late (Turok 2's Controller Pak check) | A timer counted in retraces while the original's first frames take dozens of retraces each in Mupen (loading). Not a bug; peek the timer on both sides and poke it in the script |
| Black boxes around sprites drawn in two-cycle mode | The second cycle reads the next tile as TEXEL0 (colour from one texture, alpha from another). Handled in `gfx_gx.c`; check the combiner if it appears again |
| Invalid reads inside `_svfprintf_r` at small values or 0x43300000 (the numbers being printed; Tony Hawk's Pro Skater) | A `va_list` from ultralib's `<stdarg.h>`, the MIPS one (`char *`), handed to newlib's `vsprintf`. Files compiled with `RT_CFLAGS` (ultralib's include paths) get it: use `__builtin_va_list`, `__builtin_va_start` there (`wii/thps/thps_stubs.c`). Decomp files that walk their arguments by hand (`ap = &last + 1`) need `<stdarg.h>` under `TARGET_WII` |
| A menu with one item of garbage text where there should be several, or a game picking sounds at random (Tony Hawk's Pro Skater) | A function taking `...` that walks its extra arguments from the stack through a parameter's address (`ap = (char *)&count + 4`, or a home-made `va_start` of that form). MIPS callers put them right after the named ones; the PowerPC passes them in registers. `static_checks.py` reports these (stack-varargs); use `<stdarg.h>` under `TARGET_WII` |
| Invalid reads at 0, 4, 8 just after a call to a small inline helper; Tony Hawk's Pro Skater crashed as a level started | The helper returns the address of its own local (`return &r;`). The N64 build read it back before the stack was reused; GCC returns a null pointer. `static_checks.py` reports these (local-addr); make the local `static` under `TARGET_WII` when every caller copies the value at once |
| A reverb, a table or a setting reads as zeros (log: "the game's reverb (0 sections, 0 samples)") | Its numbers are in an array declared inside an inner block and read after the block's end: the N64's stack still held them, GCC never wrote them. `static_checks.py` reports these (block-addr); make the array `static` under `TARGET_WII` |
| Instruments or effects missing when much is playing (log: "all N voices busy: ... sounds without one") | The mixer has the number of voices the game asks for (`maxPVoices`, 60 at most) and takes the least important one over when all are busy, as libultra does. A game that sets its synthesizer up without the runtime's `alInit` has to say how many: `n64rt_audio_voices()` (BattleTanx 2) |
| The level missing, characters drawn on the background colour; most triangles counted "clipped" (whole triangles off screen; Tony Hawk's Pro Skater) | A matrix local declared too short (`f32 m[4][3]`, `f32 m[12]`) whose last row is the next local on the original's stack (`copy = pos` right after it). Compare the local's offsets in the ROM's code with the function's other locals; declare the whole 4 x 4 under `TARGET_WII` and write the row into it |
| An effect that never appears (Turok 2's light rays over the Acclaim logo), a handler acting on a huge or random value | A function called only through a table in the game's data, which the callers pass a small struct by value (an 8-byte event value) and whose definition declares that parameter as an `int`. MIPS put the struct's first word in that register; on the PowerPC a struct by value is passed as a pointer to a copy, so the handler reads an address (0x9xxxxxxx). abicheck cannot see these, as no call names them: read the dispatcher's call and each handler's parameters; under `TARGET_WII` take the struct and use its first word |
| Text or a surface with dark or coloured horizontal lines that the original does not have (Turok 2's menu letters) | A tile declared with a line of 0 (`G_SETTILE`, bits 9-17). The RDP then reads row 0 for every row; the runtime decodes such a tile as one row (`gfx_f3dex2.c`, `lookup_texture_once`). If a texture still stripes, trace the frame (`N64RT_DL_TRACE`) and read the tile's line and the combiner |
| Enemies invisible and harmless while the rest of the level matches (Turok 2's attract demo); the AI's animation id a code address's low 16 bits, its animation index -1 | A test whether a value is code (`IsCodePointer`) against the address range of a function symbol plus a size. In the Wii build the symbol is the Wii function, while the value, from the game's data, is the N64 address, so a picker function was taken for an id. Under `TARGET_WII`, test the N64 ranges (their start from the decomp's layout, `versions/port_layout.us.json`); grep the decomp for range tests against function symbols |
| Something turned by a fixed angle stands a hair off, and from there on guards, cars or random numbers go other ways than the original's | GCC knows `sinf` and `cosf`: it works out constant angles itself and merges the two into the C library's `sincosf`, whose last digits are not libultra's. `$(N64_OWN_MATH)` (`wii/runtime.mk`) in the game's CFLAGS keeps its own functions; a game that calls them by another name needs them pointed at libultra's too (`--defsym=sinf=__sinf`, both Elmo games). To check: `powerpc-eabi-nm` on the ELF finds no `sincosf` called by the game |
| Random choices that differ from the original's now and then, the generator itself the same | IDO turns an unsigned number into a float in two roundings (as a signed one, then 2^32 added), GCC in one: `random() * (1.0f / U32_MAX)` differs in its last digit for values from 2^31 up. Convert the way IDO did (Perfect Dark's `RANDOMFRAC`) |
| Marks, shadows or light patches on a wall seen through what stands in front of it (Hybrid Heaven's light over a ladder), or flickering where they lie | Decals (`ZMODE_DEC`) are drawn only where they are about as far as the surface under them. How close is "about" follows the triangle's slope, as on the N64 (`decal_reach`, `gfx_f3dex2.c`), since 2026-12-27; before, it was one fixed distance |
| A solid block of colour, or a whole figure, where the original shows only a line of it (Hybrid Heaven's VS menu) | The N64 draws a decal within its reach on both sides of a surface; the Wii's depth test has one side. A game that shows it defines `n64rt_decals_both_sides` (`hh_stubs.c`): two passes, and a frame buffer with six bits a colour |
| Something shows that an invisible surface in front of it should hide | Blended surfaces that write depth do so on the N64 where they are fully see-through too; the runtime left such pixels out until 2026-12-27 |
| Every picture black from some frame on, in a test that passed before; `VK_ERROR_DEVICE_LOST` in Dolphin's part of the run log | The PC's graphics chip hung (the kernel log says so), not the port. `run-tests.sh` runs such a test again, twice at most, and `logcheck.py` reports the line |
| White squares, or surfaces with no texture, in a level's busiest rooms, and "no room" for textures in the log | More textures in use at once than the runtime has places for: 1024 until 2026-12-27, now 4096 (`MAX_TEXTURES`, `TEX_CACHE_SIZE`) |
| A camera, door or lamp that looks the wrong way or uses another object's setting, though the code reads as in the decomp | Two members of one name, one in a structure and one in an unnamed structure inside it. IDO took the outer one, GCC refuses to compile it, and renaming the wrong one compiles quietly. The original's machine code says which offset is meant |
| A colour, brightness or texture position that swings the other way for part of a cycle, or runs on where the original stands still | A negative float turned into an unsigned number: IDO gave all ones. `wii/tools/number_check.sh` (section 3) lists the places |
| One kind of ground not solid (racers sink into it or fall through), or a shape's hit test off at its edges | C written to stand in for handwritten assembly that left something out. Run it against the original's code (section 3, the shadow check) |
| Things that should move together by a seeded random number come apart, or a seed that never repeats | A 64-bit parameter (`u64 seed`) whose callers declare 32 bits. In the N64's assembly, and in code by its GCC, one register holds either (IDO's C takes two, like the Wii's); on the Wii the value became the upper half and a leftover the lower (Perfect Dark's `rng_set_seed` and `rng2_set_seed`). `static_checks.py` (param-type) compares them, with the port's own files too |
| Timed effects (flashes, explosions) that end at once, never end or do not show, while the game itself runs at the right speed | A function that reads a 64-bit clock, declared to return 32 bits in its own file and 64 in its callers'. The decomp's C matches because the compiler happened to load the other half into v1, and the callers use v1; the Wii's code loads it anywhere (BattleTanx's `func_8007B268`: the nuclear explosion of the opening was missing). The shadow check cannot see it, its C has v1 right too. `static_checks.py` (return-type) compares 64 with 32 bits |
| One object drawn somewhere else, or not at all, and only sometimes | A structure one word longer than the decomp declares it at that place, with the word given as a variable of its own behind it (BattleTanx's matrices keep a 17th word, the address of the converted matrix; one function declared 16 and an `unused = 0`). On the Wii whatever lies there is taken for it. Look for all uses once the real size is known |

Done when: every row of the coverage list has a passing script, and every
difference in the sheets has a reason.

## 5. Wii features

- **Settings menu** (HOME, or L+R+Z on a GameCube pad): video mode (480i,
  240p, sharp 240p), picture shape, exit to the loader. Game speed only for games the
  runtime paces (`n64rt_has_speed_setting`). Improvements over the original
  are options, off by default (tests run with them off): the game declares
  them in `n64rt_game_options` and its decomp patch reads
  `n64rt_opt_smooth_split` / `n64rt_opt_far_draw` (`plat.h`). Test scripts can
  turn them on with `set split=smooth` and the like. Split screen: compare
  the swaps per 60 retraces in the logs of a one-player and a four-player
  test. A game that steps by elapsed time simply runs at its cap here; one
  that lowers the cap by the number of players (Turok 2: 3 retraces a frame
  from the third player on) or skips drawing
  (the Snowboard Kids games) gets the option. The others checked (2026-12-25) keep their one-player rate.
- **240p only for 240p games**: a game the N64 showed in 480i (an
  interlaced video mode in play: the run log's "game video mode interlaced")
  is built with `-DN64RT_NO_240P` in its WII_CFLAGS; the menu then shows the
  video setting as fixed and `video=240p` is ignored.
- **240p is smoothed** (since 2026-12-25): the picture is drawn with twice
  the lines and each pair blended into one before the copy to the display
  buffer (`squeeze_picture`, `gfx_gx.c`), as the N64's own smoothing did in
  effect. Drawn as 240 bare lines, small bright things jumped from line to
  line as they moved: flicker on a CRT (Snowboard Kids 2's lamps).
  `video=240p-sharp` is the old way; a game with no memory left for the big
  picture (about 1.2 MB) falls back to it and says so in the log. Test with
  `N64RT_240P=1` (results in `wii/out/<game>-240p/`).
- **60 fps (in-between pictures)**, for every game, off by default
  (`fps=60`, settings menu "Frame rate"; `gfx_f3dex2.c`, "In-between
  frames"). The interpreter records each frame's draws and matches every
  G_VTX load with the previous frame's: the same vertices first, whatever
  their colours (by command, by address, then from anywhere), else, for
  vertices the game moves itself, the nearest of what was at that address,
  what that command drew and what came next in the drawing order, if the
  shape or the texture coordinates are the same. At the swap the recording is
  drawn again with matched vertices half way (a third and two thirds at 20
  frames a second) and shown on the retrace before the game's own frame,
  which is one retrace later than without. Nothing in the decomp changes.
  "Nearest" is measured in space, against the thing's distance and size:
  measured on screen, ground under the camera moves by whole screens between
  two frames, found no partner and was left behind (gaps along fences and
  walls), and a black bar crossed Snowboard Kids 2's start, most likely a thing
  behind the camera paired with a look-alike (2026-12-25). Scenery that has just
  come into view moves as the others drawn with its matrix did. Triangles are
  recorded whole and cut at the view's edges only after they are moved.
  After a camera cut (most things drawn once in both frames moved far) the
  in-between picture is the new frame.
  What Diddy Kong Racing and Perfect Dark showed (2026-12-25): a microcode
  whose vertices are unpacked into a buffer first must pass the game's own
  address on (by the buffer's, every load is the same one: torn sky, a
  shrunken menu background); models kept in two copies used in turn match
  neither by address nor by contents, only by drawing order (karts' wheels);
  the order also decides between equal sprites (dots on a map); a sprite placed
  about an anchor vertex needs the anchor's old place too; and a thing that
  turned by more than about 40 degrees only moves along (half way between a
  sprite and its mirror image has no width).
  They must not cost the game its pace. The number of them used to follow
  from the retraces a frame took, so a scene too heavy to draw twice looked like
  a 20-a-second game and got two (Snowboard Kids with four players: 20 instead
  of 30 for good, 2026-12-26). `pace_frame` measures the game without them
  and stops them for 2 to 16 seconds when it slips with them and not
  without; the log then says "stopped N times to keep the game's pace".
  Speed: `<test>+60fps` and the "shown" count of the retrace lines
  (`hwhealth.py`, "on TV").
  A swap is not always a new picture: a game may show its last one again when
  the next is not ready (both BattleTanx games). The drawing buffer is empty
  by then and the copy came out black; such a swap now leaves the picture on
  screen (`n64rt_gfx_is_repeat`) and counts neither as a frame of the game's
  pace nor in `hwhealth.py` ("repeated N" in the retrace lines). Before,
  30 swaps a second hid 20 pictures (2026-12-26): when a rate looks right
  and the game does not, compare "gfx tasks" with "swaps".
  What it costs is mostly remembering and matching each frame's vertices,
  not the second drawing: Turok 2 with four players spends 15.6 ms of the
  CPU on display lists with it and about 10 without, 1 ms on the in-between
  picture (Dolphin, 2026-12-26; 17.5 before that day's savings). The log has
  the times every 300 frames ("time a frame (us): lists, in-between, GPU done
  N after the CPU, waited for it"): the last two mean something on a Wii
  only, where Dolphin's GPU is done at once. A change there must leave the
  pictures as they are, bit for bit: work it out the old way beside the new
  one in a throwaway build and log any difference, as two runs of a game
  driven by the clock differ anyway.
  Check a game with `N64RT_FPS60=1 wii/tools/run-tests.sh <game> [test]`
  (port only, results in `wii/out/<game>-fps60/`): `inbetween.txt` scores
  each screenshot's in-between picture against the frames before and after
  it, "stray" being the pixels neither has nearby (torn, stretched or in a
  third place; small fast things and fine patterns count too, so look at the
  sheet) and "again" what differs when
  the frame is drawn a second time from the recording (should be 0).
  `inbetween.png` shows the worst ones.
  That sees one picture in several hundred. For what is wrong in a single one
  (Tony Hawk's floor was gone for 1/60 s now and then, 2026-12-30: "graphical
  glitches in 60 fps mode"), `wii/tools/framedump.py <game>
  <test>+60fps+speed+stamp` records every picture the TV would show with
  Dolphin's frame dump and lists those that do not fit between their
  neighbours, by the frame number each carries in its top lines (`stamp`). A
  camera cut, a flash of the game's own or a menu that changes at once is
  listed too, so look at the sheet; the same test without `+60fps` lists the
  game's own (Tony Hawk's Warehouse has a lamp that flickers: one bright
  picture after a fall, in the original as well). The dump keeps one picture
  of every two retraces, so with `stamp` only the in-between ones are shown. That fault: a piece of the level drawn from
  another copy, whose points are measured from another place. What finds no
  partner is moved as its matrix was, and the two copies' matrices do not go
  together; now only matrices of the same points count as a pair, and otherwise
  the camera's move is taken from the pieces around it (`ip_carry_like`).
  A split screen draws each piece once per player: it is looked for in the same
  viewport, and a jump of one player's camera is found by itself (`ip.views`;
  "N in a view" in the log's line of camera cuts). And which side of a
  triangle is seen is worked out where the in-between picture has it, not taken
  from the game's own: a camera passing through the plane of a wall was still
  behind it, and the wall's back hid everything for one picture.
  A game that measures its level from the camera's own tile (Harvest Moon 64)
  renumbers all of it when the camera enters the next one, and each tile has
  the numbers its neighbour had: the map went half a tile off for one picture,
  the house in two. Such a game says where it measures from with a no-operation
  in its display list (`IP_ORIGIN` in `gfx_f3dex2.c`; `MAP_ORIGIN` in its
  `map.c`), and its tiles are then known by their place in the level.
  Also read the log's "in-between: N
  of M loads matched, P pictures" line (P should be about the number of
  frames, 300 a line, unless they were stopped). `set fps=60-mid` in a test shows the in-between picture instead of
  the frame. Things that pop rather than move
  smoothly: anything with no match (objects that appear, 2D rectangles,
  texture scrolling, colours).
- **Video, baseline first**: test runs use `aspect=stretch` so screenshots
  line up with the original's, so check the other shapes separately, in this
  order, before anything else video-related: 480i with 4:3 side bars on a
  16:9 console (in a 640-pixel frame the picture is 480 wide with 80-pixel
  bars on both sides), then stretch, then 240p.
- **Controls**: the standard mapping for GameCube pad, Classic Controller,
  Wii Remote with Nunchuk, and Wii Remote held sideways. Check the game's
  buttons all work on each.
- **Saves**: next to the ROM on the SD card, in the layout N64 emulators use.
- **Multiplayer**: each N64 port maps to the Wii controller in the same slot.

Done when: everything above works in Dolphin, and the save round trip
(save, quit, start again, load) works.

## 6. Real hardware

Dolphin is forgiving, and real hardware is the final word. The tester runs
the release package from the launcher (n64toWii in the Homebrew Channel) and goes through:

- [ ] Boots with the ROM on the SD card; a clear message without it
- [ ] Wii Remote, Classic Controller, GameCube pad
- [ ] Video in this order, each before the next: 480i on a 4:3 TV setting,
      480i on 16:9 (side bars), stretch, then 240p
- [ ] Each mode of the coverage list, briefly
- [ ] Multiplayer with real controllers, if the game has it
- [ ] Save, exit through the settings menu, start again, load
- [ ] One hour of play without a freeze

Report problems with a photo of the screen and `sd:/n64wii/<game>/n64rt-log.txt`;
the runtime writes it when it detects a freeze or a GPU lock-up.

Done when: the checklist passes.

## 7. Release

- **Pin the runtime.** A game that passes its full test suite and the
  real-hardware checklist gets a line `runtime=<tag>` in its `game.conf`
  (`wii/runtime.mk`): from then on it builds with the runtime as it was at
  that git tag (`n64rt-<n>`), so work on the runtime for later games cannot
  change it. To move it to a newer runtime, run its full suite with
  `RT_CURRENT=1 wii/tools/run-tests.sh <game>`, tag the runtime if that
  version has no tag yet, and change the line. A fix only one game needs goes
  behind a setting for that game, not into everyone's runtime.

- README: the game, the decomp it builds from (with credit), its status level
  and known differences.
- `make -C wii/<game> package` (refuses a test build) makes
  `dist/n64wii/<game>/` (boot.dol, meta.xml with the name the launcher shows,
  icon.png). Games live in `sd:/n64wii/<game>/`, outside `sd:/apps`, so the
  Homebrew Channel lists only the launcher (`wii/launcher`), which finds
  every folder there with a boot.dol. A port started from the launcher goes
  back to it on exit (`n64rt/dolboot.c`); its program must load below
  0x81200000, where the launcher sits.
- Never upload the package; people build their own.
