# Banjo-Kazooie: test coverage

The scripts that check the port against the original
(`wii/tools/run-tests.sh bk <script>`). See `PORTING.md`, step 4.

The test clock is `gGlobalTimer` (`tick_addr` in `game.conf`), which counts
main loops. Every run starts without save data.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | Rare logo, the title, the attract demos left alone | `attract` | passes, log clean; the scenes change on the original's frames. The port draws its 20 pictures a second on the original's retraces or one beside them, as the loads happen to end: with the runtime of 2026-12-26 on them (diff 3), since 2026-12-27 one beside (diff up to 17 where the camera moves); the demo after frame 3400 drifts (timing) |
| New game | file select, a new game, the opening cutscenes | `newgame` | passes, log clean; matches to frame 4100, then timing |
| Spiral Mountain | Banjo's house, walking out into Spiral Mountain | `play` | passes, log clean; frames 8000-10550 match the original (diff about 5); the cutscenes before differ by timing |
| Moves | everything Bottles teaches (`learnedAbilities` poked, eggs and feathers given), on Treasure Trove Cove's beach and in the lair: flap flip, beak barge, eggs, talon trot, wonderwing, rat-a-tat rap, roll, flap, beak buster, claws, looking about | `moves` | passes, log clean (2026-12-25); median 4.6. It showed that the egg and feather pictures beside their counters were all but invisible, as Mumbo's token was in `rooms-1`: 4-bit colour tiles drawn with the palette on (`N64RT_TLUT_ANY_FORMAT`, now set) |
| Spiral Mountain | Bottles' lessons themselves, the other characters | | not yet |
| Levels | Mumbo's Mountain, entered by the game's own map change (`sGameState` poked as `transitionToMap` sets it): the level, Banjo walking in, Bigbutt | `level-mm` | passes, log clean; matches to frame 11300, then the bull and Banjo meet at another moment (timing) |
| Levels | Treasure Trove Cove at its entrance (map 7, entrance 4, as `level-mm`): the level, Banjo walking in | `level-ttc` | passes, log clean; matches the original (diff 5-7; a plant moves at another moment, 17) |
| Levels | Gobi's Valley at its entrance (map 0x12, entrance 8) | `level-gv` | passes, log clean; every frame matches the original (diff 4) |
| Levels | the other seven worlds at their entrances (as `level-mm`): Clanker's Cavern (0xB, 5), Bubblegloop Swamp (0xD, 2), Freezeezy Peak (0x27, 1), Mad Monster Mansion (0x1B, 0x14), Rusty Bucket Bay (0x31, 0x10), Click Clock Wood (0x40, 7) | `level-cc`, `level-bgs`, `level-fp`, `level-mmm`, `level-rbb`, `level-ccw` | pass, logs clean; every frame matches the original (diff 1-7) |
| Levels | Gruntilda's Lair: the first lobby (0x69, 0x12), the statue room (0x71, 2), Furnace Fun (0x8E, 2: Gruntilda's quiz with her dialogue), as `level-mm` | `lair-lobby`, `lair-statue`, `furnace-fun` | pass, logs clean; match the original (diff 2-8; an animation or the dialogue's typing a letter apart: 18-32) |
| Transitions | the jiggy window into a world (from Spiral Mountain, as `level-mm`), every few frames | `transition` | passes, log clean; every frame matches the original (diff 2-3) |
| Transitions | from the lair into a world (as `lair-lobby`, then Mumbo's Mountain): the falling jigsaw pieces, whose faces the game cuts from the framebuffer | `lair-to-world` | passes, log clean, strict clean; the pieces match the original (diff 3-18: the pieces a few frames apart). The frame before the pieces is black, as in the original (the runtime honours osViBlack since 2026-12-05; it differed by 67 before) |
| Levels | 48 rooms inside the worlds, entered one after another through the game's own map change | `rooms-1` to `rooms-4` | pass, logs clean. Underwater (rooms-2 11300, rooms-3 11030 and 11120) the default reference emulator draws no blue tint and the scores are about 40; the accurate one does (see `well`) |
| Levels | underwater: Banjo in the well | `well` | passes, log clean; scores about 40 for the tint: with `REF_GFX=angrylion` the picture is the same. Solid black until 2026-12-24 |
| Levels | the fight with Gruntilda | `gruntilda` | passes, log clean (diff 10, timing) |
| Saves | the pause menu (the frozen scene behind it, copied through the depth buffer's memory), SAVE AND QUIT: the EEPROM is written | `save` | passes, log clean; frames 10700-11050 match the original (diff about 9) |
| Saves | loading a saved game back | `load` | passes, log clean (only the N64 logo's timing differs) |

The pause menu stops `gGlobalTimer`, so `save` counts the frames it spends
there by retraces (`stallclock`, PORTING.md step 4). It stays
there for over ten seconds: until 2026-12-24 the runtime's freeze detector
watched only that clock and stopped a game left paused for ten seconds
("The game stopped responding"); now new frames count as well. Shots stop before the
attract demo after SAVE AND QUIT, which resets the clock (demo.c).

Known differences: the port runs at a different number of main loops per
retrace on heavy frames (the original takes three retraces), so scenes
timed in loops start later or earlier (NOTES.md).
