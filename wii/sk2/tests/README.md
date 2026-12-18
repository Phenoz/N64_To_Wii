# Snowboard Kids 2: test coverage

Every mode of the game, and the script that checks it against the original
(`wii/tools/run-tests.sh sk2 <script>`). A mode is covered when a script
reaches it and its screenshots match. See `PORTING.md`, step 4.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | logos, title, attract demo | `attract` | covered |
| Story | new save, intro scenes, first map | `story-start` | covered |
| Story | map: walking, shop, NPCs, unlock screens | | not yet |
| Story | each course as a story race (9 courses) | | not yet |
| Story | boss races: Crazy Jungle, Jingle Town, Ice Land | | not yet (decomp-wii.patch fixes their calls, untested) |
| Story | Speed Cross, Shoot Cross, X Cross events | | not yet |
| Story | credits, gallery | | not yet |
| Battle | 1 player vs CPU, Sunny Mountain | `race-1p` | covered |
| Battle | 2-player split screen | `race-2p` | covered |
| Battle | 3-player split screen | | not yet |
| Battle | 4-player split screen | `race-4p` | covered |
| Battle | other courses, items in use, finishing a race, results | | not yet |
| Training | training course and its instructions | | not yet (decomp-wii.patch fixes its setup call, untested) |
| Option | options menu, sound test, camera options | | not yet |
| Saves | EEPROM save, reload after a restart | | not yet (the runtime's save self-test passes at boot) |
| Wii options | 60 fps (in-between pictures) in a Battle Race (port only; the last screenshots are in-between pictures) | `fps60-race-1p` | covered |

Known differences from the original, accepted for now:

- Split screen: where the sky model does not reach the corners of a view, the
  port shows black; the N64 shows leftovers of earlier frames there.
- Story/battle cave section: the original's dark blue tint inside the cave is
  missing.
- Player shadows under the board are not drawn.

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
