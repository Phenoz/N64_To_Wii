# n64toWii

Nintendo 64 games built natively for the Wii from their decompilations.

Each game's own C code, as reconstructed by a decompilation project, is
compiled for the Wii's PowerPC processor and runs on top of a small runtime
that takes the place of the N64's system libraries, graphics microcode and
audio synthesizer. It is **not an emulator** and **not a Virtual Console
inject**: there is no N64 CPU being interpreted, and the pictures are drawn
by the Wii's own GPU.

**This repository contains no game code, data or assets.** You build each
game from your own cartridge dump, on your own computer.

## Games

More games are in progress and will be added once their decompilations' authors have agreed.

| Game | On a real Wii | Built from |
|---|---|---|
| Harvest Moon 64 | **Works well** | [hm64-decomp](https://github.com/harvestwhisperer/hm64-decomp) |
| Snowboard Kids | **Works well** | [snowboardkids-decomp](https://github.com/cdlewis/snowboardkids-decomp) |
| Snowboard Kids 2 | **Works well** | [snowboardkids2-decomp](https://github.com/cdlewis/snowboardkids2-decomp) |
| Diddy Kong Racing | **Mostly good** | [DavidSM64/Diddy-Kong-Racing](https://github.com/DavidSM64/Diddy-Kong-Racing) |
| Pilotwings 64 | **Mostly good** | [n64decomp/pw64](https://github.com/n64decomp/pw64) |
| Banjo-Kazooie | **Playable, with issues** | [banjo.decomp/banjo-kazooie](https://gitlab.com/banjo.decomp/banjo-kazooie) |
| BattleTanx | **Playable, with issues** | [TheGh0stShip/BattleTanx](https://github.com/TheGh0stShip/BattleTanx) |
| BattleTanx: Global Assault | **Playable, with issues** | [TheGh0stShip/BattleTanx-Global-Assault](https://github.com/TheGh0stShip/BattleTanx-Global-Assault) |
| Goemon's Great Adventure | **Playable, with issues** | [PandaPandel/Goemons-Great-Adventure-Decomp](https://github.com/PandaPandel/Goemons-Great-Adventure-Decomp) |
| Perfect Dark | **Playable, with issues** | [n64decomp/perfect_dark](https://github.com/n64decomp/perfect_dark) |
| Tony Hawk's Pro Skater | **Runs its tests on a Wii** | [andrewnakas/thps64](https://github.com/andrewnakas/thps64) |
| Turok 2: Seeds of Evil | **Runs its tests on a Wii** | [mgrz18/turok2-decomp](https://github.com/mgrz18/turok2-decomp) |
| Hybrid Heaven | **Runs its tests on a Wii** | [southcitycapture/hybridheaven-decomp](https://github.com/southcitycapture/hybridheaven-decomp) |
| Hot Wheels Turbo Racing | **Runs its tests on a Wii** | [orymizak/hwtr-decomp](https://github.com/orymizak/hwtr-decomp) |
| Jeopardy! | **Runs its tests on a Wii** | [TheGh0stShip/Jeopardy-N64](https://github.com/TheGh0stShip/Jeopardy-N64) |
| Wheel of Fortune | **Runs its tests on a Wii** | [TheGh0stShip/Wheel-of-Fortune-N64](https://github.com/TheGh0stShip/Wheel-of-Fortune-N64) |
| Rugrats: Scavenger Hunt | **Runs its tests on a Wii** | [TheGh0stShip/Rugrats-Scavenger-Hunt](https://github.com/TheGh0stShip/Rugrats-Scavenger-Hunt) |
| Sesame Street: Elmo's Letter Adventure | **Runs its tests on a Wii** | [TheGh0stShip/Sesame-Street-Elmos-Letter-Adventure-N64](https://github.com/TheGh0stShip/Sesame-Street-Elmos-Letter-Adventure-N64) |
| Sesame Street: Elmo's Number Journey | **Runs its tests on a Wii** | [TheGh0stShip/Sesame-Street-Elmos-Number-Journey-N64](https://github.com/TheGh0stShip/Sesame-Street-Elmos-Number-Journey-N64) |
| Donald Duck: Goin' Quackers | **Runs its tests on a Wii** | [TK22-26/donald-duck-goin-quackers-decomp](https://github.com/TK22-26/donald-duck-goin-quackers-decomp) |
| Scooby-Doo! Classic Creep Capers | **Runs its tests on a Wii** | [TK22-26/Caper64](https://github.com/TK22-26/Caper64) |

- **Works well**: played through its modes on a real Wii without known
  problems. The port is finished and built with a frozen copy of the runtime.
- **Mostly good**: plays well on a Wii, with a few known glitches.
- **Playable, with issues**: boots and plays on a Wii, but has problems you
  will notice, or large parts nobody has played on a Wii yet.
- **Rough**: runs, but with problems that get in the way of playing.
- **Runs its tests on a Wii**: its scripted test runs pass on a real Wii
  (the pictures compared with the original's, the speed and the sound with
  Dolphin's), but nobody has played it there by hand yet.
- **Not tried yet**: works in Dolphin; not run on a real Wii yet.

Every game is also checked in Dolphin against the original by scripted test
runs, and the same runs are repeated on a real Wii; each game's test list or
notes (linked below) say what is covered and where it still differs. Status
as of December 2026.

### Notes per game

- **Harvest Moon 64** ([tests](wii/hm64/tests/README.md)): plays well in 480i
  and 480p. Optional double speed in the settings.
- **Snowboard Kids** ([tests](wii/sk1/tests/README.md)): every course and mode,
  1 to 4 players, Controller Pak saves. The experimental 60 fps mode glitches
  at times. Every test passes on a Wii.
- **Snowboard Kids 2** ([tests](wii/sk2/tests/README.md)): story mode and
  Battle races for 1, 2 and 4 players. As above, 60 fps is experimental (a
  freeze it caused at the save-slot screen is fixed).
- **Diddy Kong Racing** ([tests](wii/dkr/tests/README.md)): adventure mode and
  races play well, sound included; up to 4 players. Saving and the Controller
  Pak menu still need checking on a Wii.
- **Pilotwings 64** ([tests](wii/pw64/tests/README.md)): flights with every
  vehicle play well. The water in the distance draws with errors on a Wii (a
  fix is waiting to be tried).
- **Banjo-Kazooie** ([tests](wii/bk/tests/README.md)): the Lair and every world
  load and play in Dolphin; on a Wii it plays, and its tests pass there
  (entering a world with the falling jigsaw pieces included). Saving needs
  checking.
- **BattleTanx** ([notes](wii/bt1/NOTES.md)): campaign and two-player
  battles. Enemy tanks only just started fighting back (a fix not yet tried
  on a Wii).
- **BattleTanx: Global Assault** ([notes](wii/bt2/NOTES.md)): boots and
  plays battles, and every campaign mission starts and plays, in Dolphin
  and on a Wii (checked by eye: the original runs at another speed, so not
  frame by frame).
- **Goemon's Great Adventure** ([tests](wii/gga/tests/README.md)): the start
  of the game matches the original in Dolphin, and its tests pass on a Wii
  (the opening cutscene that once locked up included).
- **Perfect Dark** ([notes](wii/pd/NOTES.md)): the menus, the Combat
  Simulator and several missions match the original, in Dolphin and in
  test runs on a Wii. The lock-ups and the stray triangles in the opening
  are fixed; the flicker at the laptop should be too, but needs a look on a
  TV.
- **Tony Hawk's Pro Skater** ([tests](wii/thps/tests/README.md)): the logos,
  the attract demo, the menus, free skating, Career Mode with its goals and
  saves, a competition and the two-player games match the original, in Dolphin
  and most of it on a Wii too. The floor that flickered on a Wii is fixed
  (checked on a TV in Career mode).
- **Turok 2: Seeds of Evil** ([notes](wii/turok2/NOTES.md)): the intros, the
  attract demo, the menus, a new game, all six worlds from end to end (by their
  doors, not played through), a boss, saving and loading, and split screen for
  two to four players match the original, in Dolphin and most of it on a Wii
  too. Needs the first US release, not Rev 1.
- **Hybrid Heaven** ([tests](wii/hh/tests/README.md)): the intro, its demo, a
  new game into play, a Battle Mode fight, and saving and loading at a save
  point match the original, in Dolphin and on a Wii. So does the story's first
  stretch, to the renewed code key (in Dolphin; the panels on a Wii too).
  Nobody has played on from there yet.
- **Hot Wheels Turbo Racing** ([tests](wii/hwtr/tests/README.md)): the menus,
  Sign In with the profile saved to the Controller Pak, races for one and two
  players to the finish, Practice and the Hot Wheels Cup match the original, in
  Dolphin and most of it on a Wii too. After the first bumps, a race's other
  cars go their own way.
- **Jeopardy!** ([tests](wii/jeopardy/tests/README.md)): a whole show (the
  rounds, Daily Doubles, Final Jeopardy! and the champion) matches the
  original, in Dolphin and on a Wii, with two and three human players too.
- **Wheel of Fortune** ([tests](wii/wof/tests/README.md)): from the logos to
  the credits (rounds, the bonus round, two players, the options) matches
  the original, in Dolphin and on a Wii.
- **Rugrats: Scavenger Hunt** ([tests](wii/rugrats/tests/README.md)): all
  three boards to the end of a game, Pick A Toy and the toy cards match the
  original, in Dolphin and on a Wii.
- **Sesame Street: Elmo's Letter Adventure** ([notes](wii/elmola/NOTES.md)) and
  **Elmo's Number Journey** ([notes](wii/elmonj/NOTES.md)): the first level on
  foot, every other kind of level, the bonus games and the end of a level match
  the original, in Dolphin and nearly all of it on a Wii.
- **Donald Duck: Goin' Quackers** ([notes](wii/ddgq/NOTES.md)): the recorded
  demos, the menus, a new game with its save on the Controller Pak, the story's
  opening and the start of every level match the original, in Dolphin and on a
  Wii. No level has been played to its end yet.
- **Scooby-Doo! Classic Creep Capers** ([notes](wii/scooby/NOTES.md)): the
  recorded demos, the menus, saving and loading, a new game, every room of the
  four episodes, two chases and the kitchen game match the original, in Dolphin
  and on a Wii. No episode has been played to its end yet. Only the cartridge's
  version 1.1 ("Rev 1").

Only the US versions are supported. Each port exists because a
decompilation project did the hard part: please credit and support them, and
report problems in their code to them, not here.

## You need your own ROM

To build a game you supply your own dump of the cartridge as a big-endian
`.z64` file (`.v64`, `.n64` and zipped ones are converted). The setup script
recognises the game from its checksum, and says which version is needed if
yours is another one (Perfect Dark, for one, needs the US version 1.1, not
1.0):

<details>
<summary>Supported ROMs (SHA-1)</summary>

| Game | SHA-1 |
|---|---|
| Harvest Moon 64 (USA) | `90631460f1876a14849df0541d534012b410a34c` |
| Snowboard Kids (USA) | `1583bacc9046a360df8ea4d536942155247e154c` |
| Snowboard Kids 2 (USA) | `5ce896fd64276948bc2b8cccd8cd51c25a9f32aa` |
| Pilotwings 64 (USA) | `ec771aedf54ee1b214c25404fb4ec51cfd43191a` |
| Diddy Kong Racing (USA, Rev 1) | `6d96743d46f8c0cd0edb0ec5600b003c89b93755` |
| Perfect Dark (USA, Rev 1) | `af8788ac4d1a57260eae9c53ffe851fcf2a3319b` |
| Banjo-Kazooie (USA) | `1fe1632098865f639e22c11b9a81ee8f29c75d7a` |
| BattleTanx (USA) | `535860d941738ac1210c20a9b80114fea0e0ff17` |
| BattleTanx: Global Assault (USA) | `805248fb0a0ee694cad8d7dc927b631d860dd8cf` |
| Goemon's Great Adventure (USA) | `9f9e860816f9e2a68bb5f4f56086e0c7450c64d7` |
| Tony Hawk's Pro Skater (USA, Rev 1) | `4900b6c92fb8df1765e91e891dccc525bb102fe1` |
| Turok 2: Seeds of Evil (USA) | `fb0400f21e3f043939ab56500c7b12a3231006f1` |
| Hybrid Heaven (USA) | `16dbc21620b52deab5c5abf8a309ac60adfbee85` |
| Hot Wheels Turbo Racing (USA) | `94913a07e49005ffd43dfdfa16ff5862bdb93748` |
| Jeopardy! (USA) | `c5bcf3eff6bcdd9e7846ce5fd5db3095db9c58ed` |
| Wheel of Fortune (USA) | `b51b28660699bf029f862f51c319a5962fe9de9b` |
| Rugrats: Scavenger Hunt (USA) | `fb2a62f1625630d6f0beb5fd00a32e12155d50e8` |
| Sesame Street: Elmo's Letter Adventure (USA) | `97777ca06f4e8aff8f1e95033cc8d3833be40f76` |
| Sesame Street: Elmo's Number Journey (USA) | `7195ea96d9fe5de065af61f70d55c92c8ee905e6` |
| Donald Duck: Goin' Quackers (USA) | `f992a60c6e28ba818900e008faab01739715ae74` or `e31a7567d408c890065029ba537f830765b17d94` |
| Scooby-Doo! Classic Creep Capers (USA, Rev 1) | `44dc4f2a148e56fe8088805cb5a860dbc3a638e2` |

</details>

The decompilation's own build splits your ROM on your machine and checks that
it rebuilds it byte for byte; the Wii program is compiled from that source
tree. At run time the Wii reads the same ROM from the SD card for graphics,
sound, text and everything else.

There is also a ready-made download on the
[releases page](https://github.com/Phenoz/N64_To_Wii/releases): the launcher
and builders to double-click on Windows or macOS (they need Docker Desktop).

**Please do not share built `.dol` or `.elf` files**: they contain the
compiled game.

## Building

Put your ROMs in one folder (US versions; `.z64`, `.v64` or `.n64`, or zipped; the
checksums are in [You need your own ROM](#you-need-your-own-rom)). One command
builds every supported game in it and makes an `sd-card` folder there with
everything for the SD card: the launcher, the games and your ROMs, each where
it belongs. Other files are skipped, with the reason.

### With Docker (Windows, macOS or Linux)

Install [Docker Desktop](https://www.docker.com/products/docker-desktop/) (on
Linux, Docker Engine is enough). Open a terminal in your ROM folder and run:

```bash
docker run --rm -it --pull always -v n64towii:/work -v "$PWD":/roms ghcr.io/phenoz/n64towii
```

In Windows PowerShell, write `"${PWD}:/roms"` instead of `"$PWD":/roms`; in
the Command Prompt, `"%cd%":/roms`.

The image holds the toolchains and no game material. The first run downloads
it (a few GB) and each game's decompilation, and builds them: from a few
minutes to an hour, depending on the games. The `n64towii` volume keeps that
work, so running it again (after adding a ROM, or to update: `--pull always`
fetches the newest image first) only builds what changed; `docker volume rm n64towii` deletes it. On a Mac with an Apple chip
it runs under emulation, more slowly.

If a game fails, the others are still built; what went wrong is in `logs/` in
your ROM folder. Running it again goes on where it stopped.

Some steps print nothing for several minutes (Hybrid Heaven and Snowboard Kids
the longest); let it run. If it says it found no ROMs although the folder has
them, Docker cannot see that folder: Ubuntu's snap version of Docker only sees
folders inside your home folder, so move the ROMs there.

### On Linux, without Docker

Ubuntu 24.04 or newer, or Debian 13 (other distributions need small changes
to `setup.sh`; Docker avoids them). Needs `git`, `make`, `patch`, `gcc`, `g++`,
`python3` (3.12 or newer) with `venv`, `wget`, `curl` and `xxd`; Banjo-Kazooie also
needs Rust (`cargo`). Everything else (devkitPPC and libogc,
MIPS binutils, the compilers each decompilation was matched with, Python
tools) is fetched or built inside this folder, without root access.

```bash
git clone https://github.com/Phenoz/N64_To_Wii.git
cd N64_To_Wii
./setup.sh /path/to/your/roms/
```

It takes ROM files as well as folders (`./setup.sh "Banjo-Kazooie (USA).z64"`).
For each game it clones the decompilation next to this folder's files,
applies the small Wii patch, builds the decompilation from your ROM, then the
Wii program; then the launcher, and the `sd-card` folder in this folder. The
first run downloads about 1 GB of toolchains. If a game fails, the others are
still built; its log is in `logs/`.

### Updating

Run the same command again (without Docker: `git pull` in the clone first).
Everything it knows is brought up to date, only what changed is rebuilt, and
the `sd-card` folder is made anew: copy its contents over the ones on your SD
card. Saves and settings are other files in the same folders, so they stay.

Every game and the launcher show the date of their build: the launcher at the
top of its list, a game at the top of its settings menu. All of one release
have the same date; the launcher marks a game that is older than itself. What
each release changed is in [CHANGELOG.md](CHANGELOG.md).

### After changing something yourself

To rebuild only the Wii programs:

```bash
source toolchain/env.sh
make -C wii/<game> package      # e.g. wii/sk2, wii/pd
make -C wii/launcher package
```

The game folders are `hm64`, `sk1`, `sk2`, `pw64`, `dkr`, `pd`, `bk`, `bt1`,
`bt2`, `gga`, `thps`, `turok2`, `hh`, `hwtr`, `jeopardy`, `wof`, `rugrats`,
`elmola`, `elmonj`, `ddgq` and `scooby`.

## Installing on a Wii

You need a Wii (or a Wii U in Wii mode) with the Homebrew Channel. Copy the
contents of the `sd-card` folder (see [Building](#building)) to the root of an
SD card. It is laid out like this (a ROM added by hand goes next to its game as
`n64wii/<game>/<game>.z64`):

```
sd:/apps/n64wii/           the n64toWii launcher: the one Homebrew Channel entry
sd:/n64wii/<game>/         one folder per game:
    boot.dol               the game, built by you
    <game>.z64             your ROM
    <game>.sra, <game>.mpk saves (made by the game)
    settings.txt           the settings menu's choices
    n64rt-log.txt          written if the game crashes or stops (send it with a report)
```

Start **n64toWii** from the Homebrew Channel. It lists the installed games (and
says which still need their ROM, or come from an older build than the
launcher) and starts the one you pick; leaving a game from its settings menu
brings you back.

### Dolphin

Turn on SD card folder sync (Config, Wii, SD Card), put the ROM in
`Load/WiiSDSync/n64wii/<game>/<game>.z64` in Dolphin's user folder, and open
`wii/<game>/<game>-wii.elf`.

## Playing

### Controls

Up to four controllers, in any mix:

| N64 | Stick | A | B | Z | Start | C buttons | L / R |
|---|---|---|---|---|---|---|---|
| GameCube controller | stick | A | B | L | Start | C-stick (X = C-right, Y = C-left) | Z / R |
| Classic Controller | left stick | a | b | ZL / ZR | + | right stick (x = C-right, y = C-left) | L / R |
| Wii Remote + Nunchuk | stick | A | B | Z | + | d-pad (C = C-down) | 1 / 2 |
| Wii Remote held sideways | d-pad | 2 | 1 | A | + | B = C-down, minus = C-up | |

Tony Hawk's Pro Skater is played on the C buttons, so there they are on the
main ones: on a GameCube controller A is ollie (C-down), B flip (C-left), X
grab (C-right) and Y grind (C-up), with L and R turning as on the N64. In the
menus A and B still do what the N64's did.

**Your own layout:** "Controls" in the settings menu (see below) lists every
button of the controller in your hands and what it presses; left and right
change it. It is kept per game and per kind of controller.

### Settings

**HOME** on a Wii Remote or Classic Controller, or **L + R + Z** together on a
GameCube controller, pauses the game and opens the settings menu. The choices
are saved to `n64wii/<game>/settings.txt`, which can also be edited by hand,
one setting per line:

| Line | Effect |
|---|---|
| `video=240p` | 240-line progressive output like the N64's, for CRT TVs, its edges smoothed as the N64 did. Offered only for games the N64 showed in 240p |
| `video=240p-sharp` | The same without the smoothing: sharper, but small details shimmer as they move |
| `aspect=4:3` | Side bars always, for a 16:9 TV (default: only when the console is set to 16:9). On a 4:3 TV they squeeze the picture |
| `aspect=stretch` | Always fill the screen |
| `speed=double` | Harvest Moon 64: 60 game steps a second instead of 30 (everything moves twice as fast) |
| `split=smooth` | Split screen at the one-player frame rate, 30 pictures a second: the Snowboard Kids games (the N64 drew 15), and Turok 2 with three or four players (20). The game runs at the same speed. In the settings menu: "Split screen" |
| `gc.x=Z` | What a button presses, for your own layout (the settings menu's "Controls" writes these). `gc.`, `classic.`, `nunchuk.` or `remote.`, the button (`a`, `b`, `x`, `y`, `l`, `r`, `z`, `zl`, `zr`, `c`, `1`, `2`, `plus`, `minus`, `start`, `up`, `down`, `left`, `right`, `c-up`, `c-down`, `c-left`, `c-right`), then `A`, `B`, `Z`, `L`, `R`, `Start`, `C-up`, `C-down`, `C-left`, `C-right`, `D-pad-up` (and so on), several with `+`, or `none` |
| `draw=far` | Snowboard Kids games: scenery and objects are drawn twice as far away in races |
| `rumble=on` | Games with Rumble Pak support: a Rumble Pak in every controller, except controller 1 in a game that saves to a Controller Pak there (default). `rumble=all` puts one in controller 1 too (that game then has no Controller Pak); `rumble=off` none. The GameCube controller's or Wii Remote's motor rumbles |
| `fps=60` | Experimental: pictures in between the game's own, so a game drawn at 30 or 20 a second is shown at 60. The game runs at its usual speed: in scenes too busy to draw twice the extra pictures pause. Things that cannot be matched from one frame to the next (2D overlays, things appearing) still move at the game's own rate |

### Saves

Saves go next to the ROM in the formats N64 emulators use, so they can be
moved between the two: `<game>.sra` for the cartridge's own save (EEPROM or
SRAM) and `<game>.mpk` for a game that saves to a Controller Pak (a raw 32 KB
image, one pak, in the first controller).

### Known limitations

- The Rumble Pak and the Controller Pak share controller 1, as on the N64
  (see `rumble` above).
- 480p needs a component cable and the console set to 480p; 240p is offered
  only where the N64 itself was 240p.
- Each game's test list notes where it still differs from the original.

## How it works

- **The decompilation, unchanged where possible.** A decompilation is C (and
  sometimes a little assembly) that compiles back into the original ROM byte
  for byte. n64toWii compiles that C with the Wii's compiler instead. The few
  changes the Wii needs are kept in `wii/<game>/decomp-wii.patch`, all behind
  `#ifdef TARGET_WII`, so the decompilation's own N64 build still matches.
- **Same memory layout.** Both machines are big-endian with 32-bit pointers.
  The N64's RAM (0x80000000 up) maps one to one onto the start of the Wii's
  memory and the program is linked above it, so addresses the game has
  hard-coded still work.
- **The runtime** (`wii/n64rt/`) replaces what the game expected from the N64:
  - libultra and NuSystem (threads, message queues, timers, controllers,
    cartridge reads, EEPROM, SRAM and Controller Pak saves), in
    `shim_libultra.c` and `shim_nusys.c`;
  - the graphics microcode: a display-list interpreter (`gfx_f3dex2.c`) for
    F3DEX2, F3DEX and F3DLX, S2DEX sprites, the original Fast3D, and the
    custom microcodes of Rare (Diddy Kong Racing, Perfect Dark),
    drawing through the Wii's GPU (`gfx_gx.c`);
  - the audio microcode: the game's own music driver runs unchanged on a
    software synthesizer (`audio_naudio.c`, `audio_abi.c`);
  - the Wii side: video modes, controllers, SD card, the settings menu
    (`plat_wii.c`).
- **Original timing.** Games are paced by the N64's video interrupt and use
  their own random-number generators, so they behave like the original.

The finished games are built with a frozen, tagged copy of the runtime, so
changes made for one game don't reach the others until they are tested with
them (`wii/runtime.mk`).

## Checked against the original

Every game has scripted test runs (`wii/<game>/tests/`): the same controller
input is played into the port, running headless in Dolphin, and into the
original ROM in Mupen64Plus, and the screenshots are compared frame by frame.

```bash
wii/tools/run-tests.sh <game> [test]       # port vs original, report in wii/out/<game>/
wii/tools/static_checks.py <game>          # decomp code that only worked on the N64 by luck
N64RT_STRICT=1 wii/tools/run-tests.sh ...  # Dolphin set up closer to a real Wii
```

Results on real hardware are tracked in
[wii/HARDWARE-TESTS.md](wii/HARDWARE-TESTS.md).

## Repository layout

| Path | What |
|---|---|
| `setup.sh` | Builds the games from your ROMs (any number) into `sd-card/` |
| `Dockerfile`, `docker/` | The Docker image that runs `setup.sh` on Windows, macOS or Linux |
| `wii/n64rt/` | The runtime shared by all games |
| `wii/<game>/` | One game: Makefile, `decomp-wii.patch`, notes, tests |
| `wii/launcher/` | The Homebrew Channel launcher |
| `wii/tools/` | Test runner, comparison and static checks |
| `wii/reference/` | Running the original in Mupen64Plus for comparison |
| `toolchain/` | Fetches devkitPPC and sets up the build environment |
| [PORTING.md](PORTING.md) | How to port a game, step by step, with every failure found so far and what it looked like |
| [wii/DECOMP-SURVEY.md](wii/DECOMP-SURVEY.md) | Which other N64 decompilations are complete |

## How you can help

You don't need to write code to help. In order of how much it helps:

1. **Play a game on a real Wii and tell us how it went.** Dolphin hides a lot
   of what goes wrong on real hardware: crashes, slowdown, graphics that only
   break on the Wii's GPU. Build a game, play it for a while, and open a
   [Hardware test report](https://github.com/Phenoz/N64_To_Wii/issues/new?template=hardware-test.yml)
   issue: which game, what you played, your video mode and controller.
   "Everything worked for an hour" is a useful report too. If a game crashes,
   attach `n64rt-log.txt` from its folder on the SD card; it contains no game
   data. Each game's test list says which parts nobody has checked yet.
2. **Report a difference from the original.** Something drawn wrong, a sound
   missing, a menu that behaves differently: open a
   [Bug report](https://github.com/Phenoz/N64_To_Wii/issues/new?template=bug-report.yml)
   with how to get there from the title screen. Describe it in words; please
   don't attach screenshots or videos of the game.
3. **Ask for a game.** A game can be ported once someone has finished a
   decompilation of it: all of its code back in C that rebuilds the original
   ROM exactly. Check [wii/DECOMP-SURVEY.md](wii/DECOMP-SURVEY.md) for the
   ones that are complete, then open a
   [Game request](https://github.com/Phenoz/N64_To_Wii/issues/new?template=game-request.yml).
   We only port a decompilation whose authors are happy with it.
4. **Port a game yourself.** [PORTING.md](PORTING.md) is the whole procedure,
   from checking a decompilation to a release, with every problem found so
   far and how it showed up. Open a
   [Port a game](https://github.com/Phenoz/N64_To_Wii/issues/new?template=port-a-game.yml)
   issue first so work isn't duplicated.
5. **Improve the runtime.** The reverb, speed on real
   hardware, the 60 fps mode: each helps every game.
   [CONTRIBUTING.md](CONTRIBUTING.md) lists the open areas.

And please support the decompilation projects: every port here exists because
of their work.

## Licence

n64toWii's own code (the runtime, launcher, tools and scripts) and its
documentation are under the [MIT licence](LICENSE). The patches to the
decompilations are under each decompilation's own terms (CC0, MIT or
GPL-3.0), listed in [wii/DECOMP-LICENSES.md](wii/DECOMP-LICENSES.md).

## Legal

n64toWii is a fan project, not affiliated with or endorsed by Nintendo or any
game's developer or publisher. Game names are trademarks of their owners and
are used only to say which game a port is for. No game code, data or assets
are distributed here: everything game-specific is built from the user's own
copy of the game.
