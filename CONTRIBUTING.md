# Contributing to n64toWii

n64toWii builds N64 games natively for the Wii from their decompilations. The
goal is to bring as much of the N64 library to the Wii as the decomp community
makes possible. You can help without writing code.

## The one rule

**No game material, ever.** No ROMs, no extracted assets, no built `.dol` or
`.elf` files (they contain the compiled game), no screenshots or videos of a
game in the repository, issues or pull requests. Players build from their own
ROM with `setup.sh`. Pull requests that add game material are closed, and the
material is removed from history.

Describe what you see in words. If a picture really is needed to explain a
graphics bug, describe it, or share it privately with a maintainer.

## Ways to help

### 1. Test on a real Wii

This is the most useful thing you can do. Dolphin is good, but only real
hardware shows crashes, slowdowns and video-mode problems.

1. Build a game from your own ROM (README, "Building").
2. Play it, ideally through the areas listed in the game's
   `wii/<game>/tests/README.md`.
3. Open a **Hardware test report** issue: what you played, how it went, your
   video mode (480i/480p/240p), controller, and the settings you changed.

If the game crashes or locks up, the runtime writes `n64rt-log.txt` next to the
ROM on the SD card (`sd:/n64wii/<game>/`). Attach it: it contains no game data.

### 2. Ask for a game

A game can be ported when a decompilation of it is finished: all of its code
in C, rebuilding the original ROM byte for byte.
[wii/DECOMP-SURVEY.md](wii/DECOMP-SURVEY.md) lists the complete ones. Open a
**Game request** issue with the game and, if you know it, the
decompilation. We port a decompilation only if its authors are happy with
it, so some requests will be declined for that reason alone.

### 3. Port a game

Read [PORTING.md](PORTING.md): it is the whole procedure, from checking whether
a decompilation is suitable (step 0) to a release. Before starting, open a
**Port a game** issue so two people do not port the same game, and so the
decompilation's maintainers can be asked first (we do not announce a port of
someone's decomp without talking to them). If they would rather not see
their decomp ported, the game is not ported here.

A port is a folder `wii/<game>/` with a Makefile, a patch for the decomp
(`decomp-wii.patch`, every change inside `#ifdef TARGET_WII` so the N64 build
still matches), test scripts, and a `setup.sh` entry. The runtime in
`wii/n64rt/` is shared: improve it rather than working around it in one game.

### 4. Improve the runtime

Open areas, roughly by how many games they would unlock:

- Flash saves, and the Transfer Pak
- S2DEX (2D sprites and backgrounds): only what the current games use
- Audio: the reverb is an approximation
- Performance on real hardware (split screen and the larger games especially)
- The 60 fps option (in-between pictures, `fps=60`): experimental
- Wii hardware differences Dolphin hides: see `wii/HARDWARE-TESTS.md` and the
  strict test mode (`N64RT_STRICT=1`, PORTING.md, step 4)

### 5. Fix a bug

Every game has test scripts that run the port in Dolphin and the original in
Mupen64Plus and compare the screenshots (`wii/tools/run-tests.sh`). A fix should
come with a test that shows it, or a line in the pull request saying which
existing test covers it.

## Pull requests

- One topic per pull request.
- Say how you checked it: which tests you ran, whether you tried it on a Wii.
- Run `wii/tools/static_checks.py <game>` for changes to a game's patch.
- Keep the N64 build matching: `#ifdef TARGET_WII` around every decomp change.

## Credit

Each port exists because a decompilation project did the hard part. Credit it
in the README, and report problems in its own code to it, not here.
