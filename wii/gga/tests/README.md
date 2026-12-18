# Goemon's Great Adventure: test coverage

The scripts that check the port against the original
(`wii/tools/run-tests.sh gga <script>`). See `PORTING.md`, step 4.

The test clock is `gGameState.frameCount` (`tick_addr` in `game.conf`), one
per pass of the game thread's loop. Every run starts without save data.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | the KCEO logo, the title screen, Start, the Rumble Pak notice | `boot` | passes, log clean; all frames match the original (diff 2-8) |
| New game | a Controller Pak (formatted fresh), the Rumble Pak notice, Choose Player, the forest intro, the castle | `newgame` | passes, log clean; every frame matches the original (diff 1-3), dialogue included |
| Story | after the castle: the Wiseman's machine (long cutscene), then the Edo world map with Goemon on it, the stick on the map | `play` | passes, log clean; every frame matches the original (diff 1-4) |
| Levels | from the world map into the first place (A on Lost'n Road), Goemon walking in it with the HUD | `stage` | passes, log clean; every frame matches the original (diff 2-6) |
| Attract demo | the title left alone: the first demo (two players replaying recorded input), then the title again | `demo` | passes, log clean (strict too); matches the original (diff 3-14, timing). Crashed until 2026-12-04 (two addresses of data in the program turned into file offsets) |
| Levels | the other stages, bosses, Impact | | not yet |
| Multiplayer | | | not yet |
