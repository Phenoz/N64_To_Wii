# Turok 2: Seeds of Evil: test coverage

The scripts that check the port against the original
(`wii/tools/run-tests.sh turok2 <script>`). See `PORTING.md`, step 4.

The test clock is `gFrameCount` (0x800B6D18), one per frame the engine
draws: every 2 retraces in the logos, 4 in the 3D intro and the levels.
Both sides have an Expansion Pak (8 MB) and, with `pak`, a freshly
formatted Controller Pak. Every run starts without save data.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | the Controller Pak check, the legal screen, the Expansion Pak screen, the Acclaim logo, the Iguana intro | `boot` | passes, log clean; matches the original to frame 750 (diff 1-6), the Acclaim logo's light rays included, except frame 600 (24): the rays turn from blue to purple there in the original, by frame 605 in the port (the clocks, below); the Iguana intro the same shots a few frames apart (870: 7; 1000: 35) |
| Title, menus | the title, the title menu, Options, Enter Cheat (the letter grid, a letter typed) | `menus` | passes, log clean; matches the original throughout (diff 4-7) |
| A new game, the first level | Single, New Game, the Rumble Pak notice, the intro cinematic, the Port of Adia: standing, walking, strafing, firing | `newgame` | passes, log clean; matches the original throughout (diff 2-6) |
| The attract demo | the title left alone: the demo level from recorded input, enemies attacking the player | `attract` | passes, log clean; matches the original throughout (diff 1-7); the test sets the title's timer so the demo starts at the same frame on both sides |

Known differences:
- The boot's Controller Pak check ends on a timer that counts retraces,
  and the original's first frames take many more of them in Mupen
  (loading, probing the pak), so its check ends at frame 5 and the
  port's at about 120. `boot` pokes the timer at frame 3, and the legal
  screen's timer at frame 50, so the runs line up (NOTES.md, "Timing").
- From the Acclaim logo on, the cinematics step by `osGetTime`, which
  runs 3.8% fast in Mupen; the original pulls ahead, 12 frames by frame
  800, 30 by 1350. A real N64 runs at the port's rate.
- The legal screen's text differs by a pixel here and there (diff 6).
- The title waits on the same clock, so left alone the attract demo (a
  level played from recorded input) starts about 100 frames later in the
  port. `attract` sets the title's timer (`modeTimer`) to 295 of 300 at
  frame 1550 on both sides, so the demo starts in step.
- After New Game the intro cinematic also runs on `osGetTime`; the
  original reaches the first level about 150 frames sooner. Both then
  stand at the start, so `newgame` waits to frame 4150 before it
  walks.

Strict pass (`N64RT_STRICT=1`): `boot`, `menus`, `newgame` and `attract` (2026-12-06) pass with a clean log and the same scores.
