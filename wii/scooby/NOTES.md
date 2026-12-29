# Scooby-Doo! Classic Creep Capers: porting notes

Decomp: github.com/TK22-26/Caper64, commit 246f3c1d (2026-12-15), MIT license.
Its README says an AI assistant helped write and test the code. All 868
functions of the game's own are C and match; 63 are assembly. Cloned to
`scooby-decomp/` (git-ignored). Version: USA 1.1 ("Rev 1"), 16 MB. The decomp
has version 1.0 too; the port does not (it would need its own build, with
`REVISION=10` and that version's addresses). It was never on the Wii's Virtual
Console.

## Status (2026-12-28)

Works in Dolphin and matches the original there (tests/README.md): boot, the
cards, the title, the five recorded demos, the menus, saving and loading, a new
game's opening, every room of the four episodes, both chases, the kitchen game
and the credits. Six of the 14 tests also in the strict mode; the demos, the
new game and the ski chase with the 60 fps setting, and the same three in 240p.
The save is the original's byte for byte (but for the pak's own serial number).
No episode has been played to its end, and it has not been on a Wii yet.

## How it is built

- The decomp's CPU build (`matching/build.py cpu --revision 1.1`) needs no ROM;
  its ELF gives the Wii build every name's N64 address. The game's variables
  sit at those addresses (`N64_FIXED_RANGES`), in 4 MB; the Wii program starts
  above, at 0x80400000.
- One function per file, as Donald Duck by the same author. `game.conf` has
  `sources=matching`, the folder in the decomp that holds `src/` and
  `include/`, for the check tools.
- The program is one segment, ROM 0x1000 at 0x80038800. `scooby_entry` copies
  its data (0x80080040 to 0x800946F0) from the cartridge. Five tables in it
  hold addresses of functions, which are the Wii's here: those come from the
  decomp's C (`matching/data`) and go into the cartridge's image in memory
  first (`gen_data.py` of Donald Duck's).
- Replaced by the runtime: libultra but for the Controller Pak's file system,
  and the synthesizer under libmus (n_audio). `GAME_DROP` and `MIXER_KEEP` in
  the Makefile have the lists, `os_names.h` the decomp's names for them.
- The assembly redone in C is in `scooby_math.c`: the matrices (numbers with 12
  bits of fraction), the heap, the searches for objects near a point, the Yay0
  decompression, memory and 64-bit helpers.

## What is particular about it

**480 by 240.** The game's picture is 480 wide (`N64RT_VI_SIZE`). The tests'
screenshots are samples of 320 by 240, where its text looks thin and broken:
the scripts say `fullres`.

**Time.** A room makes one step every second retrace, 30 a second, however
fast the machine draws; a slow one skips pictures, not steps. The cards, the
menus and the credits have loops of their own. The credits scroll with every
picture, up to 60 a second: an N64 that could not keep up scrolled slower.

**Soft edges.** The palm leaves and the fir trees are cut-out textures with
soft edges. The RDP draws them from an alpha of 32 on, the runtime from 128,
which left holes in the leaves (`N64RT_EDGE_REF=32`).

**A sound's missing argument.** `play_sound_effect` takes four; the call for
the sounds in an animation (`include/pose.h`) passes three. The fourth is what
$a3 still held, the animation's frame number, so these sounds are nearly
silent on the N64. `decomp-wii.patch` passes the same number.

**Variable arguments.** `format_to_string` read its extra arguments off the
stack, where only MIPS has them; it is in `scooby_stubs.c` now.

**Reverb.** libmus picks one of six reverbs of the game's, whole tables of
sections (`n64rt_audio_fx_load`), in n_audio's blocks of 184 samples
(`N64RT_FX_CHUNK`).

**Music speed.** The game keeps only 110 to 294 samples waiting to be played,
and sizes its next buffer by `osAiGetLength`. The runtime used to answer in
steps of the Wii's output blocks (353 of this game's samples): the queue ran
dry four times a second and the music was 2% slow. It answers as the N64 does
now, for every game (`wii/n64rt/ai_fifo.h`).

**Random numbers** start from the clock at every room (`set_random_seed`), so
two visits to a room differ, here as on the N64.

## Going straight to a room

Poke the room's name into `gRoomName` (four words), the entrance's into
`gEntranceName` (four words) and 1 into `gExitRoom`. An episode: its number (0
to 3) into `gEpisodeIndex`, 1 into `gExitEpisode` and `gExitRoom`. The names of
the 56 rooms are in `gEpisodeRooms` (0x80086BC8); `tests/tour-*.txt` go through
all of them. NECZ0921E00 has no entrance R00 (the original freezes on it): R01.

## Known differences

- No Transfer Pak: the game is told another pak is in the controller.

## Checks

`checks-reviewed.txt` has the findings that are fine. 2026-12-28, all on the
whole program: `static_checks.py` (4, one of them the sound's argument above),
`uninit_check.sh` (`request_effect_track`'s `candidate` is only used after it
is set), `bitfield_check.py` (nothing), `bounds_check.sh` (nothing),
`ptrcall_check.py` (4, all leftovers in the original's registers),
`shrunk_check.py` (6 small functions, all right), `number_check.sh`
(361 sums in eight tests: nothing).

Against the original's machine code (`shadow_check.py`, on 18 memory dumps of
six tests, eight steps of a room and of the music each): 194 of 677
functions compared on the memory the game gives them, 637 with made-up calls.
None differs but the heap's three, which keep their caller's address in every
block (`shadow.conf`), and one made-up call each of `spatialize_sound` and
`pack_fixed_matrix`, with numbers the game never has. That includes the C
written here for the original's assembly. `const_check.py`: one, an address's
offset. `alias_check.py`: nothing.
