# Hybrid Heaven tests

| test | covers |
|---|---|
| boot | the logos and the title, no presses (to frame 2300) |
| demo | the demo the title goes to after a minute, no presses (frames 2350-3600) |
| demofine | the demo's opening static, every 5 frames (2360-2460) |
| newgame | New Game, Game Start, the game note created on the Controller Pak, the Rumble Pak notice, the opening cutscene skipped with START, play, the pause menu |
| battle | Battle Mode, Creature Battle, 5 Matches without a pak (default data), the first match: walking up to the creature, the fight, the move menu |

The reference runs use mupen64plus's interpreter, the Expansion Pak off,
one count per instruction and angrylion-rdp-plus (game.conf `ref_set`,
`ref_rom_set`, `ref_gfx`; NOTES.md).

Known differences from the original (2026-12-20): `boot` is a few frames
ahead in the fade at frame 400 (23; 18 against angrylion). The demo runs
by real time: its timeline compares `osGetTime` with each cut's time
(`demoUpdateTimeline`, `demoTimeElapsed`), so a cut starts at the same
moment on both, but at a later game frame in the port, which holds 30
frames a second (2 retraces each). The original fits fewer frames into
the same time (90 against 100 in the static): the reference emulator's
clock runs 3.8% fast, and it seems to drop frames while the demo streams
its data (about 270 ROM reads a second then; not measured on its side). The opening static ends at frame 2451 in the original and 2461 in
the port; the green-lit picture gives way at 2694 and 2710; at 2950 the
original has moved to the next picture (diff 30).

The reference is drawn by angrylion-rdp-plus (game.conf `ref_gfx`;
PORTING.md, step 4, "Accurate reference"): Glide64mk2, the usual one, draws no per-pixel
noise, so it shows the opening static flat pale cyan (diff 105) and the
pictures without their faint grain. Against angrylion, which draws as the
RDP does, `demo` is 26/26 with diff 6.6 / 30.1 (19.8 / 106.3 against
Glide64mk2), and the static and grain match: the static's mean colour
(95,109,106) against (100,108,106), its grain about the same; at 3300 the
blue-tinted grain 6.5 against 5.3. `demofine` against angrylion: 19.4 in
the static (two random patterns), 75 at 2455-2460 (the static's end).

`newgame` and `battle` (2026-12-21): 15/15 (5.5/20.0) and 28/28 (3.4/6.5),
logs clean. The title menu takes the stick, not the D-pad. The opening
cutscene runs by real time like the demo: at 2850 both show the TV static
(random, 20.0), and the port's "REC" caption is already up.

Strict mode (2026-12-21) passes `newgame` and `battle` with the same scores.

`AUDIO=1 ... battle` (2026-12-21): the same music and effects at the same
pitch and level (per band within a few points); the windows' match is
0.25-0.99, lowest where the presses' sounds fall at slightly different
moments.

Not covered yet: a save made in the game and loading it.
