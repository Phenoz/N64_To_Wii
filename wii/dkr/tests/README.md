# Diddy Kong Racing: test coverage

Every mode of the game, and the script that checks it against the original
(`wii/tools/run-tests.sh dkr <script>`). See `PORTING.md`, step 4.

The test clock is `gSPTaskNum`, which flips on every frame the game draws.
Every run starts without save data.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | intro, the attract mode left alone | `attract` | runs; scenes depend on loading time, so frames differ from the original (see NOTES.md) |
| Menus | Rare logo, intro, title, player select | `menus` | covered |
| Menus | game select, track select, vehicle select | `race-ancient-lake` | covered |
| Menus | adventure file select, new file, initials | `adventure` | covered |
| Menus | options: language, audio options (stereo, mono, headphones), save options | `options` | covered |
| Adventure | opening flyover, Taj's introduction on the hub island | `adventure` | covered to frame 3800; then Taj's talk ends later per drawn frame (timing) |
| Adventure | driving the hub (held A: the port's kart reaches Taj again, the original's the water) | `adventure` | runs cleanly; diverges by timing |
| Adventure | a race: Ancient Lake reached with the game's own level teleport (poked once the kart drives on the hub island, after Taj's intro) | `adventure-race` | passes, log clean (2026-12-05); frames differ by timing. Poked during Taj's intro, as before, the level load hung in the decompressor (`huff_decode`): a moment the game never loads a level at |
| Rumble Pak | `race-ancient-lake` with a Rumble Pak in controller 1 (`set rumble=all`) | `rumble` | passes, log clean; the motor goes on and off about 200 times in the race (the port's log), as the game pulses it |
| Adventure | a battle arena: Fire Mountain (Dino Domain's egg battle, lava) | `adventure-fire-mountain` | runs cleanly; frames differ by timing. Teleported after Taj's intro since 2026-12-07 (poked during it, the port froze in `huff_decode`, as `adventure-race` did); the port's kart has reached Taj again by then, so Taj's Options menu stays over the level. Both sides now show a three-lap race (8th, lap 1/3) on purple ground at map 11, not a battle: the arena may need its own map number |
| Adventure | Taj's first challenge offer (ten balloons, poked) and its flag | `taj` | the flag (`Settings.tajFlags`) goes to 1, then 3, at the same frames on both sides; pictures differ by timing as in `adventure` |
| Adventure | a boss: Tricky's intro scene | `boss-tricky` | the scene draws like the original; the port is behind in time; the boss race itself not reached yet. Teleported after Taj's intro since 2026-12-07 (poked during it, the port froze in `huff_decode`, as `adventure-race` did); the port's kart has reached Taj again by then, so Taj's Options menu stays over the level |
| Tracks | Ancient Lake on the game-time clock (`clockstep sLogicUpdateRate`) | `race-gametime` | passes; the race timers agree within 0.05 s, the karts still drift apart (physics steps differ) |
| Adventure | keys, trophies, the other battle arenas | | not yet: the level teleport into Icicle Pyramid (map 27) leaves both the port and the original on a view of the sky after Taj's talk (2026-11-21); battles likely need the hub's door |
| Tracks | Tracks mode, Ancient Lake, car, the start and driving | `race-ancient-lake` | runs cleanly; frames differ by timing (race clock per frame), see NOTES.md |
| Tracks | Dragon Forest, Boulder Canyon, hovercraft | `race-boulder-canyon` | runs cleanly; frames differ by timing |
| Tracks | Snowflake Mountain, Everfrost Peak, plane | `race-everfrost-peak` | runs cleanly; frames differ by timing |
| Tracks | the other tracks, five a script, entered with the game's level teleport (`gen_tracks.py` writes these) | `tracks-1` to `tracks-4` | all load and race, logs clean (2026-12-24); the port's kart is talking to Taj when the test teleports, so his menu lies over its pictures (as in `adventure-race`); frames differ by timing |
| Adventure | the hub rooms of the five worlds | `hubs` | all load, logs clean; frames differ by timing |
| Adventure | the other boss races | `bosses-1`, `bosses-2`, `boss-tricky-2` | `bosses-1` and `boss-tricky-2` pass; Tricky's second race froze in the music player until 2026-12-24 (NOTES.md) |
| Multiplayer | 2 players, number of racers, split-screen race | `race-2p` | covered (frames 1800-3600 match the original) |
| Multiplayer | 4 players, four-way split screen | `race-4p` | covered to frame 2600; then karts take other lines (timing) |
| Multiplayer | 3 players, battle and challenge modes | | not yet |
| Saves | save options with a Controller Pak inserted: game pak panels, erase choice | `options-pak` | covered (no Controller Pak panel shows on either side) |
| Saves | EEPROM kept across power off, time trial ghosts on a Controller Pak | | not yet (power off: real Wii, see HARDWARE-TESTS.md) |
