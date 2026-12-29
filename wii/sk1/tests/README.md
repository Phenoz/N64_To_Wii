# Snowboard Kids: test coverage

Every mode of the game, and the script that checks it against the original
(`wii/tools/run-tests.sh sk1 <script>`). A mode is covered when a script
reaches it and its screenshots match. See `PORTING.md`, step 4.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | logos, attract demo, title, START to the main menu | `attract` | covered |
| Menus | player count, Controller Pak check, Rumble Pak prompt, character select, game menu, course and board select | `race-1p` | covered |
| Battle Race | 1 player vs CPU, Rookie Mountain | `race-1p` | covered |
| Battle Race | Big Snowman, Sunset Rock, Night Highway, Grass Valley, Dizzy Land | `course-big-snowman`, `course-sunset-rock`, `course-night-highway`, `course-grass-valley`, `course-dizzy-land` | covered (start and first stretch) |
| Battle Race | bonus courses Quicksand Valley, Silver Mountain, Ninja Land (unlocked with `pokeb`: `progressionLevel` = 3) | `course-quicksand-valley`, `course-silver-mountain`, `course-ninja-land` | covered (start and first stretch) |
| Characters | bonus character Shinobin (unlocked with `pokeb`: `characterFlags` bit 0) | `character-shinobin` | covered (selected, and a Rookie Mountain race) |
| Skill Game | Trick Game on Animal Land (the course this mode uses) | `trick-animal-land` | covered |
| Battle Race | 2-, 3- and 4-player split screen, Rookie Mountain | `race-2p`, `race-3p`, `race-4p` | covered (start and first stretch) |
| Battle Race, option | the 4-player race with `split=smooth` | `race-4p-smooth` | passes, log clean (2026-12-25): 30 pictures a second instead of 15, in step with the original (diff 10.0 / 28.1; without the option 23.7 at most) |
| Battle Race, speed | the 4-player race with `split=smooth`, the computer riding for all four (`isCpu` poked), three screenshots: for the frame rate on the Wii (`hw-batch.sh`) | `speed-4p` | port only; 30 a second throughout, in Dolphin and on the Wii (2026-12-26) |
| Battle Race | a race of one lap (`gRaceLapCount`) ridden by the computer in the player's place: items and shots in use, the goal, rank and prize money, back through the menus to the next race | `race-finish` | passes, log clean (2026-12-25); the riders drift apart, the goal comes at the same frame |
| Skill Game | Speed Game on Rookie Mountain | `skill-game` | covered |
| Skill Game | Shot Game on Rookie Mountain: shots at the snowmen (Z), the goal, the prize money, the best list, back to the course menu. The computer steers but for the moment of each shot (`isCpu` poked) | `shot-game` | passes, log clean (2026-12-25); median 14.6, the ride and the goal alike |
| Time Attack | Rookie Mountain against the clock | `time-attack` | covered |
| Training | cornering lesson, practice run | `training` | covered |
| Board Shop | the shop and its board list | `board-shop` | covered |
| Board Shop | buying a board (money and stock set with `poke`, so the port only) | `buy-board` | covered |
| Options | multiplayer settings | `options` | covered |
| Ending | the last cup's race won (`progressionLevel`, `cupPlacements` poked): Congratulations, the gold pass, the staff roll (its first 4000 frames) | `credits` | passes, log clean (2026-12-25); median 4.7. The trophy picture behind Congratulations is missing in the reference (Glide64mk2); with the accurate renderer (`REF_GFX=angrylion`) it is there, as in the port |
| Saves | Controller Pak: blank pak, save from the game menu, the game finds it and loads it | `save-pak` | covered |
| Wii options | 60 fps (in-between pictures) in a Battle Race (port only; the screenshots are in-between pictures) | `fps60-race` | covered |

Known differences from the original, accepted for now:

- No Controller Pak, so nothing is saved, and the Rumble Pak is absent.
- The attract demo starts 3 game steps later than on the original (step 267
  against 264, watched with `gRaceDemoPlaybackEnabled` at 0x80121b59 on both
  sides) and stays 3 steps behind, so the demo frames show the racers a little
  further back and "PUSH START BUTTON" blinks in the opposite phase. The demo's
  camera cut at step 600 comes one step earlier on the port (595 and 605
  match, 600 does not), so the script shoots 610. The logos,
  the title and the main menu line up. Not a speed difference: the scores do
  not grow over the demo.
- Races drift apart after the start: the racers end up in different places
  (in `race-2p` player 1 is a place further ahead by frame 3440, with an item
  the original does not have). The pictures themselves match. Not traced to a
  cause yet: compare a racer's position on both sides to tell an input-timing
  edge from a physics difference.
- `save-pak` frame 3250: "Checking Controller Pak" turns into "Check complete" a
  few steps later on the port; the screens before and after match.
- Quicksand Valley: the port reaches the race about 60 steps (2 seconds)
  later than the original, from the course banner on (frame 2930); the race
  then matches with that offset. Not a missed press (the script was shifted
  by 10 steps with the same result) and not seen on the other courses. Cause
  not found yet: something before this course's race waits longer on the
  port.
- Trick Game: at the same counted step the port's time limit is a little
  lower (2'51"13 against 2'51"66 at step 3400). The clock drops once per game
  update on both sides, and over steps 3000-3400 the original made 200
  updates and the port 218, so in this mode the test's step counting and the
  game's updates do not line up the same way on both sides. The pictures
  match; most likely a counting artifact, not confirmed.
- Player-count menu (frame 1820 in the split-screen tests): the banner slides
  in a step or two apart.
- The original's frame 60 has a line of small text at the bottom ("FB READ
  ALWAYS: OFF ..."): the reference emulator's video plugin, not the game.

Wii options (off in every test above; `set split=smooth` or `set draw=far` in
a script turns them on): smooth split screen skips `gFramebufferRenderInterval` (every other step with 2 to 4 players) in `updateFramebufferRenderScheduler`; far drawing
doubles the race camera's far plane (2800 to 5600, `configureViewport`; Silver Mountain keeps its own) and the object range in `isPositionNearCurrentRaceViewportCamera`, which only draw functions use. Checked in Dolphin: 4-player races at 30 pictures a second
instead of 15, and more distant scenery in the 1-player race. Speed on a real
Wii with either on is not measured yet.

Reported from a real Wii:
- Fixed: buying a board crashed. The board list's price display
  (`drawCourseSelectCourseDescription`, despite the decomp's "course" names
  these are the boards: 3 kinds x 4 levels) wrote two glyphs past its
  8-entry array for prices of 10000 and more; the end marker 0xFFFF landed
  in a saved register (the crash showed 0xFFFF4830). Three smaller overflows
  of the same kind were fixed with it: the price panel's text buffer and two
  race HUD buffers. Reproduced and checked in Dolphin with `buy-board`.
- Settings menu slow to open and close (this game only): its frames are
  copied out by a game thread, which could copy a finishing frame over the
  menu, and the platform's thread waited for such a copy before handling
  input. The menu now has its own display buffer and the retrace never waits
  for a copy in progress. Not reproducible in Dolphin (it shows the menu
  either way); to be confirmed on the Wii.

The race in `race-1p` depends on the length of the loading before it: a
build whose unpacking code is a few instructions slower starts the race a
frame or so apart, so the script's fixed presses steer the rider elsewhere
(the scores of 2026-12-24, 9.4 / 28.1 to 12.0 / 49.0, came with the shift
masks; the same build without them and with 8 no-ops in the unpacking loop
moved as much). Judge it by the menus and the start, not by the race's score.

All 29 tests were run again on 2026-12-29 with the runtime that answers
`osAiGetLength` as the N64 does (`wii/n64rt/ai_fifo.h`): the scores are the
earlier ones or a little better. 0.22% of the sound missing in `race-1p` before, none now; its match
with the original from 0.34 to 0.88.
