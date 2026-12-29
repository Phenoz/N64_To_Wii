# Snowboard Kids 2: test coverage

Every mode of the game, and the script that checks it against the original
(`wii/tools/run-tests.sh sk2 <script>`). A mode is covered when a script
reaches it and its screenshots match. See `PORTING.md`, step 4.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | logos, title, attract demo | `attract` | covered |
| Story | new save, intro scenes, first map | `story-start` | covered |
| Story | the first race won (its result poked) and the scene after it, the tour of Snow Town, walking to the board shop, buying a board | `story-shop` | passes, log clean; one passer-by walks elsewhere |
| Story | the other shops' and people's screens, unlock screens | | not yet |
| Story | each course as a story race (9 courses) | `story-<course>` (from `gen_story.py`) | pass, logs clean; the start and the course match, later the riders drift apart (their AI and items) |
| Story | boss races: Crazy Jungle, Jingle Town, Ice Land | `boss-<course>` | pass, logs clean (the same drift) |
| Story | Speed Cross, Shoot Cross, X Cross events | `speed-cross`, `shot-cross`, `x-cross` | pass, logs clean; X Cross showed the red start line below |
| Story | ten courses ridden for 3600 frames, the computer steering the player: 26 pictures each along the course | `ride-<course>` (from `gen_story.py`) | pass, logs clean (2026-12-25); all of the scenery along the way looks as in the original. The riders drift apart as above, so the pictures are looked at, not compared one to one |
| Story | the gallery: all five channels (courses, boards, characters, music, rumours) and entries of each. Reached through the board shop's door (`storyMapLocationHandlers` poked); the game opens it later in the story | `gallery` | passes, log clean (2026-12-25); every frame matches (median 5.9) |
| Story | the credits, whole, and the save screen after them; the session set to the state after the last level's closing scene while the save slot is chosen (`gSchedulerPool`) | `credits` | passes, log clean (2026-12-25); every picture and name matches (median 4.3) |
| Battle | 1 player vs CPU, Sunny Mountain | `race-1p` | covered |
| Battle | 2-player split screen | `race-2p` | covered |
| Battle | 3-player split screen | `race-3p` | passes, log clean; the riders drift apart as in the other races |
| Battle | 4-player split screen | `race-4p` | covered |
| Battle, option | the same race with `split=smooth` | `race-4p-smooth` | port only (its frames count drawn pictures, twice as many); 30 pictures a second instead of 15, and at equal times both races are at the same places (2026-12-25) |
| Battle, speed | the same with the computer riding for all four (`isCpuControlled` poked; with four players the riders lie 0x1080 bytes further on than with one), three screenshots: for the frame rate on the Wii (`hw-batch.sh`) | `speed-4p` | port only; 30 a second throughout, in Dolphin and on the Wii (2026-12-26) |
| Battle | a race of one lap ridden by the computer in the player's place (`lapCount`, `isCpuControlled` poked): items, the goal, WIN!, back through the menus to the next race | `race-finish` | passes, log clean (2026-12-25); the riders drift apart, the player wins at the same moment in both |
| Training | training course and its instructions | `training` | passes, log clean; showed the red start line below |
| Option | the options' battle rules (coins, shops, laps), back to the title | `options` | passes, log clean; goes on into Training, whose start line the default reference emulator draws wrong |
| Option | sound test, camera options | | not yet |
| Saves | saving at the phone in Snow Town, quitting to the title, loading the file back (star and gold kept) | `story-save` | passes, log clean |
| Pausing | over ten seconds on the pause menu | `pause-long` | passes (port only) |
| Wii options | 60 fps (in-between pictures) in a Battle Race (port only; the last screenshots are in-between pictures) | `fps60-race-1p` | covered |

The red start line ran out over the snow in Training and X Cross: the
runtime blended the colours of flat-shaded triangles (PORTING.md, the table
of failures). Fixed on 2026-12-24 (Training's frame 2260 matches
`REF_GFX=angrylion`; Glide64mk2 draws the line wrong too), in this game since
its move to n64rt-3 (2026-12-25).

Known differences from the original, accepted for now:

- Split screen: where the sky model does not reach the corners of a view, the
  port shows black; the N64 shows leftovers of earlier frames there.
- The small snow spray behind a moving board is in the port's pictures and not
  in the reference's: Glide64mk2 leaves it out, angrylion draws it as the port
  does (`story-jingle-town`, 2026-12-24).

(Until 2026-12-24 this list also had the cave's blue tint and the shadows under
the boards as missing: both are drawn, `story-jingle-town` 3040 and 2320.)

Wii options (off in every test above; `set split=smooth` or `set draw=far` in
a script turns them on): smooth split screen skips `osViExtendVStart(1)` (the decomp's name for the frame-skip setter) in the split-screen race setup; far drawing
doubles the race far planes (3800, and 3000 in split screen; the boss race keeps its own) and the cull box in `isObjectCulled`, which only draw functions use. Checked in Dolphin: 4-player races at 30 pictures a second
instead of 15, and more distant scenery in the 1-player race. Speed on a real
Wii with either on is not measured yet.

Reported from a real Wii, not looked into yet:
- 240p: the lights in the tunnel of the first story stage flicker. The game
  does not blink them (steady on the original, frame by frame): 240 bare lines
  with no smoothing made their edges jump from line to line. 240p is smoothed
  since 2026-12-25; to be checked on the TV.
- Draw distance "Far" made little visible difference in a story-mode race
  (2026-12-26): it did reach them (story and Battle races set their cameras up
  in the same place, race_session.c, and `story-sunny-mountain+far` shows more
  of the track), but the haze hid most of it. `gSPFogPosition` counts in
  thousandths of the depth range, not of the distance, so with the far plane
  twice as far out the haze only moved from 1950-3200 units to 2630-5500. It
  now runs from 3000 to the far plane (7600). To be looked at on the TV.

Arguments left out in the decomp's C and passed by the original (found
2026-12-27 with GCC's warning for casts between function types; both passed
under `TARGET_WII`):
- `renderSprite` (sprite_table.c) calls `setupAndEnqueueSprite` without its
  eleventh argument, the render flags: the original stores 0 there. On the
  Wii the flags were whatever that place on the stack held.
- `startSongWithSingleFxBank` (player.c) starts a song without its marker;
  the register still held the song's address in both builds.

All 42 tests were run again on 2026-12-29 with the runtime that answers
`osAiGetLength` as the N64 does (`wii/n64rt/ai_fifo.h`): the scores are the
earlier ones or a little better. 1.39% of the sound missing in `race-1p` before, none now; its match
with the original from 0.58 to 0.83.
