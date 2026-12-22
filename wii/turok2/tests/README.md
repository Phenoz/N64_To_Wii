# Turok 2: Seeds of Evil: test coverage

The scripts that check the port against the original
(`wii/tools/run-tests.sh turok2 <script>`). See `PORTING.md`, step 4.

The test clock is `gFrameCount` (0x800B6D18), one per frame the engine
draws: every 2 retraces in the logos, 4 in the 3D intro and the levels.
Both sides have an Expansion Pak (8 MB) and, with `pak`, a freshly
formatted Controller Pak. Every run starts without save data.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | the Controller Pak check, the legal screen, the Expansion Pak screen, the Acclaim logo, the Iguana intro | `boot` | passes, log clean; matches the original to frame 750 (diff 1-6), the Acclaim logo's light rays included, except frame 600 (24): the rays turn from blue to purple there in the original, by frame 605 in the port (the clocks, below); the Iguana intro too (870: 4; 1000: 6; before `refclock`, below, 7 and 35) |
| Title, menus | the title, the title menu, Options, Enter Cheat (the letter grid, a letter typed) | `menus` | passes, log clean; matches the original throughout (diff 4-7) |
| A new game, the first level | Single, New Game, the Rumble Pak notice, the intro cinematic, the Port of Adia: standing, walking, strafing, firing | `newgame` | passes, log clean; matches the original throughout (diff 2-6) |
| The attract demo | the title left alone: the demo level from recorded input, enemies attacking the player | `attract` | passes, log clean; matches the original throughout (diff 1-7); the test sets the title's timer so the demo starts at the same frame on both sides |
| Saves | the save room (what a save portal does: warp 999), Save, the pak's Save Note screen, "Save was successful", Go Back; the pause menu, Quit, back to the legal screen; START past the logos, Single, Load, the note list, Note Info, Load? Yes: back in Port of Adia, walking and firing | `save` | passes, log clean; matches the original throughout (diff 3-6) but frame 2400 (25: the save room's cinematic a few frames apart) and 4750 (9). Note Info's play time reads 0:00:35 against the original's 0:00:37 |
| Later levels | River of Souls, Lair of the Blind Ones, Hive of the Mantids, Primagen's Lightship, Death Marshes, each by the cheat menu's warp: its opening cinematic, then walking, turning and firing at the start | `river`, `lair`, `hive`, `ship`, `marshes` | pass, logs clean; river, lair and marshes match the original (diff 1-6), ship mostly (13 at most: a cinematic the walk sets off) |
| Fights | Hive of the Mantids: enemies shoot the player from the start (health 100, 94, 88, ...), the plasma rifle picked up; the Blind One (the boss's arena by the warp): its swipes, the player firing and strafing | `hive`, `boss` | pass, logs clean; the same fights, the hits a frame or a few apart (median diff 9-11; the red flash of a hit on one side only gives the high frames) |
| Two players | Multi (offered with two controllers), Deathmatch, Blood Lust and its settings (a fixed arena), both players joining with START, the character and name screens, the split screen, both walking and firing | `multi` | passes, log clean; the menus match (diff 6), the arena and the split screen too, but the players start in different places (below) |

Known differences:
- The boot's Controller Pak check ends on a timer that counts retraces,
  and the original's first frames take many more of them in Mupen
  (loading, probing the pak), so its check ends at frame 5 and the
  port's at about 120. `boot` pokes the timer at frame 3, and the legal
  screen's timer at frame 50, so the runs line up (NOTES.md, "Timing").
- From the Acclaim logo on, the cinematics step by `osGetTime`, which
  runs 3.85% fast in Mupen; the original pulled ahead, 12 frames by frame
  800, 30 by 1350. A real N64 runs at the port's rate; the tests now run
  the port's clock at Mupen's (`refclock`, below).
- The legal screen's text differs by a pixel here and there (diff 6).
- The title waits on the same clock, so left alone (without `refclock`) the attract demo (a
  level played from recorded input) starts about 100 frames later in the
  port. `attract` sets the title's timer (`modeTimer`) to 295 of 300 at
  frame 1550 on both sides, so the demo starts in step.
- After New Game the intro cinematic also runs on `osGetTime`; without
  `refclock` the original reached the first level about 150 frames sooner. Both then
  stand at the start, so `newgame` waits to frame 4150 before it
  walks.

How the tests get there (2026-12-21):
- `refclock` in every script: the game's cinematics step by `osGetTime`,
  which runs 3.85% fast in Mupen (it counts video clock cycles); the
  port's clock then runs at the same rate. Without it the boot's Iguana
  intro was 30 frames ahead in the original by frame 1000 (diff 35, now 6).
- Levels: a poke sets every level's key (`unlockedCheats`), which puts
  Cheats on the title menu; its last line warps to any level. The opening
  cinematics last a different time per level, so the script holds at
  frame 2100 until the cinema has put the player back (`sync 2100
  801307ac from <warp>`, the cinema's `restored` word, cleared at the warp:
  the boot's cinematics set it too).
- Saves: `save` asks for warp 999 by poking the scene's warp request, as
  CScene__RequestWarp does; the level stays dark after the save room on
  both sides (no portal sent the player there).
- Two players: the arena's load shuffles the spawn points with the game's
  random numbers, and around it the port draws 8 more than the original
  (129 against 121); seeds held at one value through the menu do not
  change that, so each player starts somewhere else on the two sides.
  Open: what makes the 8 draws (NOTES.md).

Not covered yet: a full level played to its end, the keys and the Hall of
Portals, Frag Tag and Team Blood, three and four players.

Strict pass (`N64RT_STRICT=1`): `boot`, `menus`, `newgame` and `attract` (2026-12-06) pass with a clean log and the same scores.

Strict and software-renderer passes (2026-12-19): every test (5) passes with `N64RT_STRICT=1`, logs clean; `newgame` passes with `N64RT_GPU=sw` (10 screenshots, diff 3.0 / 6.3).

Strict pass (2026-12-21): `save`, `river`, `lair`, `hive`, `ship`, `marshes`, `boss` and `multi` pass with `N64RT_STRICT=1`, logs clean, the same scores.
