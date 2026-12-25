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
| Story | credits, gallery | | not yet |
| Battle | 1 player vs CPU, Sunny Mountain | `race-1p` | covered |
| Battle | 2-player split screen | `race-2p` | covered |
| Battle | 3-player split screen | `race-3p` | passes, log clean; the riders drift apart as in the other races |
| Battle | 4-player split screen | `race-4p` | covered |
| Battle | other courses, items in use, finishing a race, results | | not yet |
| Training | training course and its instructions | `training` | passes, log clean; showed the red start line below |
| Option | the options' battle rules (coins, shops, laps), back to the title | `options` | passes, log clean; goes on into Training, whose start line the default reference emulator draws wrong |
| Option | sound test, camera options | | not yet |
| Saves | saving at the phone in Snow Town, quitting to the title, loading the file back (star and gold kept) | `story-save` | passes, log clean |
| Pausing | over ten seconds on the pause menu | `pause-long` | passes (port only) |
| Wii options | 60 fps (in-between pictures) in a Battle Race (port only; the last screenshots are in-between pictures) | `fps60-race-1p` | covered |

The red start line ran out over the snow in Training and X Cross: the
runtime blended the colours of flat-shaded triangles (PORTING.md, the table
of failures). Fixed in the current runtime on 2026-12-24 (`RT_CURRENT=1`;
Training's frame 2260 matches `REF_GFX=angrylion`; Glide64mk2 draws the line
wrong too), not in n64rt-2, which this game is pinned to.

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
- 240p: the lights in the tunnel of the first story stage flicker (not
  compared with 480i; the game may blink them every other frame, which 480i's
  field blending would soften).
- Draw distance "Far" made little visible difference in a story-mode race:
  the option changes the Battle-race camera setup (race_session.c) and the
  object cull box; story races may set their cameras up elsewhere, and the
  pop-in may come from another limit (objects spawned by track sector).
