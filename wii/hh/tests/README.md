# Hybrid Heaven tests

| test | covers |
|---|---|
| boot | the logos and the title, no presses (to frame 2300) |
| demo | the demo the title goes to after a minute, no presses (frames 2350-3600) |
| demofine | the demo's opening static, every 5 frames (2360-2460) |
| newgame | New Game, Game Start, the game note created on the Controller Pak, the Rumble Pak notice, the opening cutscene skipped with START, play, the pause menu |
| battle | Battle Mode, Creature Battle, 5 Matches without a pak (default data), the first match: walking up to the creature, the fight, the move menu |
| items | Battle Mode's item menu: the cursor moved by stick through rows and columns; names, counts and models of the item under it (2026-12-26; the row was ignored before) |
| savepoint | a save at the first save point: New Game, the opening cutscene sent on to room 10 (its exit room poked on both sides), walking into the booth, Save play data? Yes, the location, Save completed (AREA 2-1), the Rumble Pak notice, back to play |
| loadsave | the pak `savepoint` ends with: CONTINUE on the title, DATA LOAD, Load this play data? Yes, Load completed, the area's title card, the hero stepping out of the booth in room 10 |
| fightdemo | the recorded fight the title plays after the intro movie (skipped with START): the attack menu, combos, a throw, steps, in room 0xDA; crashed at its start until 2026-12-23 |
| opening | the story's first minute with stick and buttons only: the first door, the man by the crates, talking with A, the Code Key (model, name, count) |
| codekey | the story's first goal with stick and buttons only: `opening`, then all the man says, down the ladder, the lower room's doors, the corridor with its drones and beams, the code changer: the key put in, renewed and taken back, and back out of the door |
| panel | a wall panel: the first gate's, moved to where a New Game starts, used with the Code Key: its messages up to "Renewal completed" |
| pickup | an item taken from an item box (the save booth of room 10 turned into one: none is in the game's rooms): the box opens, the item's model, name and count |
| versus | VS Mode: two controllers, a fighter each, the stage select, the fight |
| vsmenu | VS Mode's fighter select, frame by frame: the coloured line that moves up a body as it appears, and nothing of the body above it |
| winfight | the same fight as one of the story's, won against creature 11 (health poked to 0): the creature recorded for Battle Mode, on both sides (peeks) |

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

`savepoint` and `loadsave` (2026-12-23): 15/15 (3.4/6.1) and 13/13
(3.1/6.1), logs clean, matching at every screenshot. The first save point
is in room 10 and the game starts in room 0; the opening cutscene (demo 0)
exits to the room in `gDemoExitRooms[0]`, which `savepoint` sets to 10 on
both sides while it plays (demo 1 exits to room 10 in the game). The
booth is an item box of style 2; walking into it starts the save. Before
2026-12-23 the hero stopped in its doorway on the port: the walk-in calls
`objTurnToPoint2` as `func_801C4908`, declared with integer parameters,
and the float wrappers matched declarations by name only (NOTES.md).

The gauge at the top left in play had no blue ring on the port until
2026-12-23 (its camera's projection was empty: NOTES.md, `80007BD0.c`). Too
small for the scores: look at the picture (`newgame`, frame 3420).

`codekey` (2026-12-28): 35/35 (4.6/47.3), log clean: the same steps on both
sides from the ladder to the renewed key (17 at most), the drones and the
beam in the same places, the hero on the same spot at the end. The talk
(4100 to 5300) has the same words from other sides: its camera draws its
angles at random (`messengerTalkCamera`). Now and then a run has taken one
step more when the stick lets go, which used to end at another place, so both
sides put him on one spot before the talk.

`fightdemo` (2026-12-23): 20/20 (30.9/47.2), log clean; it matches to
frame 4700 (5-7, but 15.7 at 4350 as the fight fades in), then the fight
goes another way. The random seed (`gGameWork` + 0x2A, randInt) is 0 on
both as the fight loads and gives the same numbers, about one a frame, but
the port is two draws ahead from the start (it begins drawing two frames
sooner), and the first result that differs, around 4740, sends the
recorded presses into another fight. From there only that it plays on is
checked. Enemy 0xF5, whose start routine was also wrong, is in no test.
