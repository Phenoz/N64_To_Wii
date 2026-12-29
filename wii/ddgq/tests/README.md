# Donald Duck: Goin' Quackers tests

| test | covers |
|---|---|
| attract | boot, the notices, the title, and the first recorded demo (the city) |
| demo-haunted-3-1, demo-haunted-3-4, demo-haunted-3-b | recorded demos 2 to 4: the haunted house, inside and on its roofs |
| demo-inca-4-2, demo-trail | recorded demos 5 and 6: the temple, the forest |
| newgame | START at the title: the language and main menus, at the Wii's own speed |
| story | a new game: a save slot and its name (written to the Controller Pak), the opening scenes, walking in the hub |
| load | the save `story` made, loaded, into the hub |
| menus | that save again: SAVE over it, OPTIONS, DELETE, from the pause menu |
| pause-long | the first level paused for 900 frames |
| tour-forest, tour-city, tour-haunted, tour-inca | every level of the four worlds: its start, running and jumping |
| tour-rest | EndMap, Credits, GameOver, and back to the menu |

How they line up: a demo brings its own input, random numbers and step
times; `sync ... gRandom+4` starts counting on both sides at its first random
number. The story and the tours play by hand with fixed 50 ms steps and fixed
random numbers: two pokes change one instruction each of the original's
`playback_mode` and `random_seed`, and the port's test build takes them as the
sign to do the same (`ddgq_test_poked`). `newgame` runs without them.
No fast-forward (`fastforward=no`): it saves this game's boot one second, and a
level then starts some steps later against the count, so `pause-long` and
`story` no longer show the scenes of a normal run.

The original is drawn by angrylion (`ref_gfx` in `game.conf`): the usual
reference renderer leaves the haze out of this game's skies.

Differences that are fine (median per test 4 to 11, 2026-12-28): scenes where
Donald walks (story 3105 to 3165, tour-forest 1100, the starts in pause-long)
score up to 37. The original's pictures lag its steps by one or two, the port's
by none, and a button's release can land one step apart. The movement itself
is the same: over a walk of 20 steps in `trail` the camera's position (801c98f0)
agrees to the third decimal at every step.
Since 2026-12-29 `attract` 1600 (20) is one picture off: every step's camera
position is still the original's to the last bit.
