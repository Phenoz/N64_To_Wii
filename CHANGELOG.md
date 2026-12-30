# What changed

Each game and the launcher show the date of their build (see
[Updating](README.md#updating)).

## 2026-12-30

Much of this comes from the first players' reports. Thank you.

**Updating and building**
- **Updating now really updates.** Until now each game's Wii patches were put
  in only the first time its decompilation was downloaded. Later versions
  built new code against old patches, and a download that was interrupted was
  never patched, so that game failed every time. Running the builder again
  repairs both.
- A ROM of another version or country is named ("this is the US version 1.0 of
  Perfect Dark; the port needs the US version 1.1"), and so is a changed copy.
- Zipped ROMs are taken.
- When a game fails, the end of its log is shown and all of it is kept in
  `logs/` in the ROM folder.
- Builders to double-click, for Windows and macOS (`easy-build/`).
- Every build has a date: in the launcher, which marks older games, and in
  each game's settings menu.

**Controls**
- GameCube controller: L is the N64's Z and Z its L.
- "Controls" in the settings menu: choose what each button presses, per game
  and kind of controller.
- Tony Hawk's Pro Skater: the C buttons (ollie, flip, grab, grind) are on the
  main buttons of every controller.

**Sound**
- Both Elmo games: the music played one and a half times too fast, with clicks,
  a third of a second late.
- Turok 2: the voices in the intro and the cutscenes.
- Each game's own reverb, as on the N64, instead of one stand-in for all.
- Each game has as many voices as it had on the N64 (up to 48 instead of 32),
  and gives them up the way it did there when all are busy.
- Diddy Kong Racing and Banjo-Kazooie at their full volume.
- Four players at 60 fps: up to a fifth of the sound was missing in the first
  seconds of a Turok 2 match, and BattleTanx: Global Assault crackled.
- Perfect Dark in 240p: a tiny gap in the sound every second or two.

**Picture**
- Changing "Video output" in the settings menu between the console setting and
  "240p, sharp edges" crashed the game, at once or a little later. Since the
  builds of 25 December. Part of the picture was also black for a moment after
  other changes.
- Tony Hawk's Pro Skater: the board and shoes are no longer hidden behind the
  skater's own shadow while rolling, and the shadow is evenly dark.
- 60 fps setting: a piece of the floor could vanish for a single picture, a
  quick black flash (Tony Hawk's Pro Skater). In a split screen, a player whose
  camera jumped (put back on the track, a match's introduction) had one picture
  half way between the two places. A camera passing through a wall's plane
  (Perfect Dark, before a match) could show the back of that wall for one.
  Harvest Moon 64's map jumped by half a tile for one picture, several times a
  second while walking, and the farmhouse came apart.
- "Picture shape" says what it does: side bars are for 16:9 TVs, and squeeze
  the picture on a 4:3 one.
- The settings menu looks the same in 240p as in 480i, with letters of the same
  size.
- In the settings menu one push of the stick is one step. A stick springing
  back could move the mark on, so that A changed another setting.

**When something goes wrong**
- A crash shows a readable screen and is written to `n64rt-log.txt` in the
  game's folder on the SD card. That file is what makes a report useful.
- A game that stops without crashing says so on the TV after 10 seconds, with
  where it stopped. A photo of that screen is as good as the file.
