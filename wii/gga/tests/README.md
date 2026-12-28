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
| Levels | 205 stages of all five areas, entered one after another by the game's own scene change: castles, towns, checkpoints, boss rooms, shops, houses | `stages-*` (from `gen_stages.py`, which lists the stage numbers) | areas 1 to 5 and the rooms run so far pass, logs clean. The diving stages (Ryugu 2-1-4/5, Castle 2-2, Laputa 5-2-1) were black or noise until 2026-12-24: the shimmer draws the picture back over itself |
| Levels | the house `3 MINKA4`, with the child in pink | `stages-houses-3` | crashed on entering until 2026-12-24 (variables laid out in another order; PORTING.md, the table of failures) |
| Levels | a diving stage by itself | `dive` | passes, log clean (diff 3) |
| Levels | the five Impact battles: the boss's entrance, the cockpit, punches, the chain pipe | `impact-1` to `impact-5` | pass, logs clean; all five match to the end or nearly (worst 14-28, late in fights 1, 3 and 4). They drifted apart from 3650 on until 2026-12-25: the fights go by `gGameFrameCount` (% 5, % 30, sines), which runs 5 ahead of the script's frames on the port (it gets to its first controller read later); the tests set it |
| Levels | Dochuki, the last boss of area 5 | `boss-5` | the platform is green with `REF_GFX=angrylion` and in the port, blue in the default reference emulator, which draws its two textures wrong |
| Pausing | over ten seconds on the pause menu | `pause-long` | passes (port only) |
| Multiplayer | two players in one level, Goemon and Ebisumaru (`gPlayer2Chara` and `gPlayer2Lives` poked; the second one joins later in the story), in five stages of the first area, both running, jumping and hitting | `coop` | passes, log clean (2026-12-25); median 9.4, the enemies' timing. Stages 0x17, 0x18 and 0x1c opened this way with two players hang on the original too: not in the test |
