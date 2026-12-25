# Tony Hawk's Pro Skater: test coverage

The scripts that check the port against the original
(`wii/tools/run-tests.sh thps <script>`). See `PORTING.md`, step 4.

The test clock is the game's retrace count (0x800F5664, read by the game
as its clock): script frames are retraces, 60 a second. Every run starts
without save data and without a Controller Pak unless the script has `pak`
(a fresh one). A run's two-minute clock counts down twice as fast as the
retraces (about 3500 of them). The port gives the game
4 MB (the Wii program sits above the N64 image), so it shows "Expansion
Pak not found".

| Area | What | Script | Status |
|---|---|---|---|
| Boot | the Expansion Pak and Controller Pak notices (A at each), the copyright screen, the Activision, Neversoft and Edge of Reality logos, the attract demo | `boot` | passes, log clean; matches the original to frame 1200 (diff 1-2); in the demo (1500, 1800) the same skaters, tricks and places, a few frames apart (below) |
| Attract demo | Tony Hawk in the warehouse, a shot every 20 retraces | `demo` | passes, log clean; matches to frame 1300 (diff 1-5), then the same run with the camera and the skater a few frames apart (diff 6-37) |
| Menus | START at the demo and the title, the main menu (six items; Down skips Two Players, greyed out with one controller), Options and its Player 1 Controls page, B back | `menus` | passes, log clean; matches the original throughout (diff 2-3) |
| Free skate | the Rumble Pak notice, Select Player (Tony Hawk), Select Board, Select Course (Warehouse), the loading tip, then skating: ollies, the quarter pipe, a bail, the spray off the board in the wet corner, the score HUD | `freeskate` | passes, log clean; matches to the level start (frame 3700); once skating, the same run a few frames apart (below) |
| Camera close to ramps | as `freeskate`, a picture every 4 retraces from 3900 to 4896; `skate-close-uncut` the same drawn the old way (`noflatcut`: triangles past the near plane all flat), to compare | `skate-close`, `skate-close-uncut` | port only (the run drifts from the original's here); in Dolphin and on a Wii (over the network) both pass with clean logs, the Wii's pictures as Dolphin's, nothing stray (2026-12-18) |
| Stage start, player settings | `stage-start` in 240p (`set video=240p`) and at 60 frames a second (`set fps=60-mid`, the in-between pictures), as a player may have them set (Wii tests otherwise leave the card's settings out) | `stage-start-240p`, `stage-start-fps60` | port only; pass in Dolphin with clean logs, the floor as steady as in `stage-start` (2026-12-18) |
| Career, saving | a fresh Controller Pak (`pak`): Career Mode, New Game, Select Player, Board and Course (Warehouse), the tape challenges, the two-minute run (ollies), Statistics, the menu, Save Career: Save game? Yes, the name (one letter, START), Save successful (3872 bytes on the pak) | `career-save` | passes, log clean; matches the original on every menu and save screen (diff 1-3); frame 3900 is in the level's fade-in, a few retraces apart (diff 26), and the run itself a few frames apart, as in `freeskate` (2026-12-18) |
| Career, goals and loading | the score set to 15,500 during the run (`pokep`), the 5,000 and 15,000 point goals: You got 2 tapes!, New level (the School unlocked), Save career? Yes, the name, Save successful, Statistics (2 of 5 tapes), the high scores, Quit (Save career? No), Career Mode, Load Game, the save on the pak, Select Player (2 tapes), Select Board, Select Course (Warehouse, then the School) | `career-goal` | passes, log clean; matches the original throughout (diff 2-9) but for frame 3900, the fade-in as in `career-save` (2026-12-18) |
| Two players | a second controller: Two Players from the main menu, both players' selections, split screen in the Warehouse, both skating | `twoplayer` | passes, log clean; matches the original to frame 3300 (diff 2-4), then the same run with the cameras a few frames apart (diff up to 53 once the skaters are in different places) (2026-12-19) |
| Courses | the first seconds of every other course, unlocked by poking (written by `gen_levels.py`) | `level-school`, `level-mall`, `level-skate-park`, `level-downtown`, `level-downhill-jam`, `level-burnside`, `level-streets`, `level-roswell` | pass, logs clean (2026-12-24) |

Strict pass (`N64RT_STRICT=1`, 2026-12-05): `boot`, `menus` and `freeskate`
pass with clean logs and the same scores.

Known differences:
- No trick scores reliably from a script (flat-ground ollies with each
  button in the air gave 50 points once), so `career-goal` sets the
  score: the skater's object is allocated, at a different address in the
  original, and `pokep` reaches it through the global 0x800D61A8.
- Fixed 2026-12-18: every few frames the floor near the camera came out
  smeared in wavy streaks (`stage-start` frame 3740; the floor flickering
  on the TV), its triangles past the near plane drawn without perspective.
- The attract demo runs a few frames apart from the original after its
  first second. The game's logic steps are not tied to retraces, so a
  picture taken at a given retrace shows a slightly different moment; the
  run itself (path, tricks, camera cuts) is the same.
- Free skate runs a few frames apart from the original once the skater
  moves, for the same reason: the pictures at 4000-5300 show the same
  places and moves with the camera slightly elsewhere (diff 10-21).
- Audio matches (the logo jingles, menu music, level music and effects at
  the same levels). Left and right were swapped before 2026-12-06 (the
  runtime's output order, in every game); since then the left-right
  balance of `menus` and `freeskate` matches the original's.

Strict and software-renderer passes (2026-12-19): every test (11) passes with `N64RT_STRICT=1`, logs clean; `stage-start` passes with `N64RT_GPU=sw` (100 screenshots, diff 4.4 / 9.8).
