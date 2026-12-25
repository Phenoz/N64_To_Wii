# Waiting for a real Wii

What has changed since each game was last tried on real hardware, and what to
look at. The full checklist is PORTING.md, step 6. Tick items off here (or
delete them) as they are tried; add a line whenever a change needs a check
that Dolphin cannot give.

Problems: a photo of the screen and `sd:/n64wii/<game>/n64rt-log.txt`.

## Release builds and third batch on the card, 2026-12-24 evening

Every game's release build on the card, on the runtime of today (Harvest
Moon and the Snowboard Kids games too, built with `RT_CURRENT=1`; their pins
are not moved yet).

- [x] Batch (2026-12-25, builds of that night): `gga dive`, `gga
  stages-houses-3` (one house crashed before), `bk well` (blue tint
  underwater), `pd gadgets`, `dkr boss-tricky-2`: all 5 pass, 30 frames a
  second, sound as in Dolphin, logs clean, pictures as in Dolphin.
- [ ] On the TV: any of the three older games for a few minutes, as before.

## Second batch of 2026-12-24

- [x] `bk save` on the Wii: over ten seconds on the pause menu, then SAVE AND
  QUIT; every frame matches, no freeze message.
- [x] `sk2 training`, `boss-jingle-town`, `boss-crazy-jungle`,
  `boss-ice-land`: full speed, logs clean (runtime n64rt-2, so Training still
  has the red start line running over the snow).
  All four start up to 60 steps later than in Dolphin and the original (the
  white flash before the start is in the picture of 2260, not 2200): the
  course takes longer to load from the card. The high scores of their first
  pictures are that, not a drawing fault.
- [ ] On the TV, Banjo-Kazooie with the camera
  underwater (dive in Treasure Trove Cove or Clanker's Cavern): a blue tint
  over the picture. It was solid black until 2026-12-24.
- [ ] On the TV, Training's start line has a
  sharp edge and the snow beside it stays white.
- [ ] On the Wii, a diving stage of Goemon's
  Great Adventure (`gga dive`; the first ones are in Ryugu): the scene with a
  slow shimmer. Black or noise until 2026-12-24. The GPU copies its picture
  into a texture for it, which no game did before: watch the frame rate too.

## Flags that were never recorded (2026-12-24)

- [x] `dkr taj` on the Wii (2026-12-24): the flag goes to 1, then 3, as in
  the original.
- [ ] Diddy Kong Racing: with enough balloons Taj offers his challenge once,
  and his menu has it afterwards; a world key's scene plays once.
- [ ] Hybrid Heaven: a creature beaten in the story appears in Battle Mode's
  Creature Battle after saving (new kinds; `winfight` checks the record).

## Perfect Dark's light glare (2026-12-23)

- [x] `pd mission1` and `defection` on the Wii (2026-12-24): the skylight's
  glare is there (7.1 / 8.3 against the original), 30 frames a second as in
  the batch before the change.
- [x] `pd combat-sim-2p` again (second batch of 2026-12-24): the two-player
  arena, at the scores of Dolphin's run. Before, it went into Solo Missions. Its
  one long push of the stick moved the menu one entry, not two (real time;
  the Wii drew the menu at 45 frames a second). Two taps now, in all three
  Combat Simulator tests; the two-player arena itself ran on 2026-12-09.
- [ ] Lights glare again (gone since 2026-12-11 through a runtime change for
  another game). On the TV: the skylight of the Carrington Institute, right
  after choosing a player, has a bright glow with rays; walking with the gun
  drawn stays as fast as before (the CPU now waits for the GPU in mid-frame
  to read the lights' depths).

## Runtime of 2026-12-19: clock from start-up, per-pixel noise (all games but HM64, SK1, SK2)

- [x] osGetTime now counts from the start of `main` instead of from the
  Wii's real-time clock (Hot Wheels' race timer went negative). Every
  Dolphin test of the other games is unchanged. On the Wii: one network
  test of any game, to see it boots and runs as before (`hw-test.sh net
  bt1 battle`).
  (2026-12-22: bt1 battle passes on the Wii, 7.0/18.0 as in Dolphin.)
- [ ] Untextured draws that use the N64's NOISE input now get per-pixel
  noise from a small random texture, with the RDP's 8 levels (a quarter
  of the pixels black, a quarter white; 2026-12-20). Hybrid Heaven's demo
  is the main user (the static before it, the faint tinted grain over its
  pictures); in Dolphin both now match the original drawn by an accurate
  RDP plugin (angrylion). Perfect Dark's shield and camera screens
  use it too. On the TV: does Hybrid Heaven's static look
  like TV static, grey-cyan and grainy, rather than a flicker or a flat
  colour?
- [ ] Freeing textures waits for the GPU only when it has had work since
  it was last idle (the cache frees many at once; Hot Wheels lost 190 ms
  in a frame). If that were wrong, a texture the GPU still draws from
  would be overwritten: a garbled surface for a frame, after a level
  change or in busy scenes, in any game.
  (2026-12-22: none in the fourth batch's 33 tests, Turok 2's level warps
  and Hot Wheels' races included; still worth an eye in long play.)
- [x] Hybrid Heaven (`hh`) and Hot Wheels Turbo Racing (`hwtr`) had
  never run on a Wii (both pass strict mode in Dolphin): `hw-test.sh net
  hh demo`, `hw-test.sh net hwtr menus race`.
  (2026-12-22, fourth batch: 33 tests of Hybrid Heaven, Hot Wheels, Turok 2,
  Tony Hawk, Jeopardy and BattleTanx all pass on the Wii, logs clean, the
  same frame rate and sound as Dolphin, no lock-ups.)
  Hybrid Heaven at 30 fps (the demo's fine-grained run 28.5, timed across
  screenshots), Hot Wheels at 60, split screen included. Release builds of
  both are on the card (n64wii/hh, n64wii/hwtr) to try by hand.
- [x] New tests of 2026-12-21 for both (one card trip: `hw-batch.sh
  prepare hh:newgame,battle hwtr:save,signin,twoplayer,modes,practice,airtime`;
  `signin` right after `save`: it loads the profile `save` wrote). On the Wii the
  test builds use their own pak file (`<game>-test.mpk`), so the
  player's saves are not touched. Hybrid Heaven: a new game writes its
  note to the pak, the intro skip leads into play, a Battle Mode fight
  shows the move names. Hot Wheels: the name typed at Sign In is kept
  ("AB"), the split-screen race's frame rate (`health.md`).
  (2026-12-22: all pass. Sign In's moving background is a few frames
  further on than in Dolphin, 33 against 12 at its worst: timing.)

## Hybrid Heaven: float wrappers and saving (2026-12-23)

- [ ] The gauge at the top left in play has its blue ring (missing before
  the build of 2026-12-23 afternoon; matches the original in Dolphin).
- [x] 22 more calls convert floats passed as integer bits (calls through
  an address name: the save point's walk-in, effect spawns, a camera
  move, the item icon's screen position), and `savepoint`, `loadsave`,
  `newgame`, `battle`, `fightdemo` on the Wii. (2026-12-23, second card:
  all five run to the end, logs clean; saving and loading match the
  original at every screenshot. In `battle` the punch at 3350 does 5
  damage, 3 in Dolphin: another random number. The first card had the
  release as its test program, so nothing ran; `prepare` now checks.)
- [ ] By hand: walk into a save booth (the first is in Dr. Bross's lab,
  area 2), save, power off, Continue and load it.
- [x] The title left alone crashed as the recorded fight after the intro
  movie began (seen on the Wii twice, 2026-12-23; fixed): `fightdemo`
  plays that fight on the Wii as in Dolphin, to its last screenshot.
- [ ] By hand: leave it on the title for 15 minutes (movie, title, fight,
  title), and see that it goes on.

## Tony Hawk's two players (2026-12-19)

- [x] `wii/tools/hw-test.sh net thps twoplayer`: split screen in the
  Warehouse, both views drawn (they were black before; the fix is in the
  game's build, not the runtime). Passes in Dolphin.
  (2026-12-22: passes on the Wii, 29/29, 30 fps.)
- [ ] By hand, two controllers: is the split-screen frame rate playable,
  and do both views look like one-player mode's (floor, flicker)?

## Tony Hawk's Career mode tests (2026-12-18)

- [x] `wii/tools/hw-test.sh net thps career-save career-goal` (or a batch):
  a Career run, the goals, saving to the Controller Pak and loading it, on
  the Wii's SD card (the test's own `thps-test.mpk`; the player's save is
  not touched). Both match the original in Dolphin. The Wii was not on
  the network when they were written.
  (2026-12-22: both pass on the Wii, saving and loading the test's pak.)

## Builds from 2026-12-18 on: mipmaps (all games), near-plane triangles split (Tony Hawk)

Two runtime changes, both clean in Dolphin (one test per game, 2026-12-18):
- Mipmaps: surfaces the N64 draws with texture LOD now use the Wii GPU's
  mipmaps (Banjo-Kazooie, Perfect Dark, Pilotwings 64, Tony Hawk use them).
  [x] On a Wii over the network (2026-12-18): `bk lair-lobby` 6.4 / 7.4
  (6.3 / 7.5 before), `pw64 hangglider-beginner` 14.8 / 49.8, `pd
  defection` 8.4 / 99.9 (its late frames vary run to run): all pass, logs
  clean.
- Tony Hawk's flickering floor (the user's video of 2026-12-18, Career mode,
  from the start and all through the stage): found and fixed. Big floor
  triangles reaching from under the camera past the near plane were drawn
  flat, without perspective-correct texturing: every few frames the floor
  came out smeared in wavy streaks (in Dolphin too; `stage-start` frame
  3740). Now only the part past the near plane is drawn flat. [x] On a Wii
  over the network (2026-12-18): `stage-start` passes (worst 9.5), the
  floor even, its brightness following the original's; `skate-close` and
  the old way (`skate-close-uncut`) matched Dolphin's pictures.
  [x] A person at the TV (2026-12-18, the release build sent over the
  network, Career mode, the Warehouse): "working great".

Release builds with both changes on the card since 2026-12-18 15:40 (the 17
games on the current runtime; Harvest Moon and both Snowboard Kids are
pinned and unchanged; saves, ROMs and settings untouched).
- [x] Rugrats `boot` on a Wii (2026-12-18): whole frames, all 640 columns
  filled (game.conf `fastforward=draw`); passes, 7.7 / 57.1.

## Builds from 2026-12-17 on: new link order (all games)

Every game's program changed layout: the source lists are now sorted the same
way on every machine (`LC_ALL=C`), so the code is linked in another order. In
Dolphin one test per game and BattleTanx 2's whole suite pass (2026-12-17).
BattleTanx 2 also had five N64 function addresses mapped to the wrong function
(fixed). The current release builds on the card predate this.

Release builds with the new order on the card since 2026-12-17 23:00 (all
20 games and the launcher; saves and ROMs untouched).

### Fourth test batch, on the card since 2026-12-17
Start n64toWii from the Homebrew Channel and leave it (46 tests, about an
hour and a half), then bring the card back for `wii/tools/hw-batch.sh
collect`. It runs:
- one test of every game (the new link order);
- all of BattleTanx 2's, the 18 new `campaign-*` included (every mission
  of the campaign; in Dolphin all load and play with a clean log);
- all five of Goemon's. Its enemies were reported drawn wrong on
  2026-12-04, before the full RAM clear and the near-plane fix; in the
  Wii's run of `demo` on 2026-12-08 they look right (the rolling heads,
  the ninjas), and Dolphin's software renderer draws them right too;
- Tony Hawk's `stage-start` (every second frame of the stage starting,
  where the glitches were seen; never run on a Wii yet) and `freeskate`.
  Through Dolphin's software renderer, drawing as the Wii's GPU does, all
  100 frames of `stage-start` match the original (worst 9.8).

- [x] The batch ran to the end (2026-12-18): all 46 pass, `health.md`
      flags nothing.
- [x] Goemon: enemies right in `demo` and `stage` (both match the
      original on the Wii); the README's note on enemies is gone.
- [x] Tony Hawk: `stage-start` passes (worst frame 9.5), and the floor's
      brightness follows the original's frame by frame. But on the TV
      (the user's video, 2026-12-18) distant floor shimmers and smears as
      the camera moves: the game draws some surfaces with mipmaps (texture
      LOD on, two-cycle mode, measured in Dolphin), which the runtime did
      not do. Mipmaps are done now, but in Tony Hawk only one small object
      uses them: the floor was something else, fixed (above, "Builds from
      2026-12-18 on").
- Also seen on the TV: BattleTanx 2's Alcatraz has long brown poles
  across the view, in front of the tank: the original draws them too.
  Rugrats' screens were cut at 320 of 512 columns in its tests only (the
  fast-forward skipped the list that sets the wide scissor; game.conf
  `fastforward=draw` now; whole frames on the Wii, 2026-12-18).

## Third test batch, on the card since 2026-12-14

Start n64toWii from the Homebrew Channel and leave it (74 tests, about two
hours); then bring the card back for `wii/tools/hw-batch.sh collect`. It
runs every test of Jeopardy!, Wheel of Fortune, Rugrats, both Elmo games
(their first time on a Wii; their release builds and ROMs are on the card
too), Harvest Moon 64 and both Snowboard Kids (on n64rt-2), and one test of
each other game (the two newest runtime changes). `collect` now also checks
each test's speed and sound against Dolphin's run (`health.md`), so the
speed and "is there sound" items below need no one at the TV.

- [x] The batch ran to the end; the reports and `health.md` say what's left.
      (2026-12-14: all 74 ran, no GPU lock-up; 73 pass against the
      original. Snowboard Kids 2's `fps60-race-1p` froze in the save-slot
      screen's EEPROM wait (two N64 thread priorities share one Wii
      priority), fixed in da74ee9 and on the card. `health.md`: every test
      at Dolphin's frame rate with its sound; across all 185 Wii runs so
      far only Perfect Dark's `mission1` is borderline, 30 frames a second
      against Dolphin's 33.5.)

## Release builds on the card, 2026-12-12 13:11 (all but HM64, SK1, SK2)

The GPU FIFO fix (no lock-ups in the 72-test batch), and two runtime
changes made for Jeopardy! and Rugrats that reach every game: an alpha
test the RDP passes by coverage is no longer applied, and a depth clear
in the middle of a frame is drawn. One test per game passes in Dolphin.

- [ ] Any game: plays as before for a few minutes, with no lock-up (no
      `n64rt-log.txt` with "GPU did not finish" afterwards).
      (2026-12-14, third batch: no lock-up in any test of any game; playing by hand
      still to do.)
- [ ] Perfect Dark: the opening's Carrington Institute without the stray
      triangles on the TV.
- [ ] Any game: nothing that should be see-through drawn solid, and
      nothing missing behind a second camera (the two runtime changes).

## Tests over the network (new 2026-12-08, works on the Wii)

First run 2026-12-08: `hw-test.sh net pw64 sea-high` found the Wii on the
home network by itself, sent the program, and got all 8 full-size
screenshots back in 95 seconds (16 MB of log).


`wii/tools/hw-test.sh net <game> <test>` sends the test
program to the Homebrew Channel and gets the log back over the network: no
card swaps. To try once: the Wii on the Homebrew Channel's main screen (the
script finds its address), and the first run is `pw64 sea-high` (2 minutes,
full-size screenshots of the high rocket-belt flight). What can go wrong:
the PC's firewall blocking port 4300 (the script then says the program did
not connect), the Wii not on the same network, or the program not reaching the PC (its
screen then says "test over the network: no script from ...").

### The sweep of 2026-12-08

`wii-sweep.sh` ran Perfect Dark, Banjo-Kazooie, BattleTanx 1 and
2, Goemon and Diddy Kong Racing on the Wii. What it
showed, and what the next run should check:

- [x] Perfect Dark ran 8-16 frames a second through its opening cutscenes
      and after loading a stage (frame buffers the game had moved were read
      back pixel by pixel), so its tests fell behind the original. Fixed;
      in Dolphin the intro now holds 30. Rerun `intro`, `defection`,
      `deepsea` and `villa`: in step with the original now? And watch the
      laptop scene: is the break-up at its start gone with the slowdown?
      (2026-12-09, release build on the card: "ran pretty smooth", but some
      flicker in the opening cutscene, most of all Joanna at the laptop.
      The Wii's screenshots of it, frame by frame (`laptop2` over the
      network), show every frame whole: the flicker was in what the TV
      showed. With two display buffers, a frame was copied into the one
      still on screen until the next retrace; a third buffer fixes it.)
      (2026-12-12/14 batches: `intro`, `defection`, `deepsea` and `villa`
      pass on the Wii, at Dolphin's frame rate.)
- [ ] Perfect Dark's opening with the third display buffer: any flicker
      left, at the laptop or elsewhere in the cutscene? Any game: does
      anything else look different (the third buffer is in every game)?
      (2026-12-09: still glitching, video: huge flat triangles across the
      screen in Carrington Institute after START, Joanna at the computer;
      one run of several was clean. The card's log had "GPU did not
      finish" in every run. Not reproduced in Dolphin, the software
      renderer included. Causes found: the depth read for the lights'
      glare without waiting for the GPU, and GPU commands from game
      threads. Fixed; does it still happen? Does the log still get "GPU
      did not finish"?)
- [ ] The settings menu (HOME) with a Wii Remote and Nunchuk: up and down
      with the Nunchuk's stick and with the Remote's d-pad (2026-12-09: it
      took only the stick; the d-pad is the C buttons with a Nunchuk).
- [x] Perfect Dark, 2026-12-09 evening: still the huge triangles after the
      lock-up fixes, and no n64rt-log.txt (no GPU lock-up) that run. Next:
      the sweep's `ci-intro` on the Wii (screenshots every 2 frames, and
      the log now names triangles with vertices that are not a number,
      "not a number dropped"; such triangles are now dropped, which Dolphin
      does by itself). Do its frames show the triangles?
- [x] Perfect Dark's stray triangles (Joanna's model flung across the
      screen in the Carrington Institute opening while the camera is far
      from her): real Wii only, every run (`ci-intro` on the Wii,
      2026-12-10); never in Dolphin, strict mode, slowed drawing, or with
      every light forced visible. Lead from the PC port: chrTick's
      far-away shortcut (chr.c, "always interpolate", fgsfdsfgs/perfect_dark
      908aa355), tried under TARGET_WII in the working tree, NOT committed:
      Dolphin passes but Combat Simulator's run parts from the original at
      frame 3450 (median 33 -> 44). Next: `hw-test.sh net pd ci-intro` with
      it. If the triangles go, find what reads the stale frame slot instead
      of dropping the shortcut. (Reading the code, 2026-12-10: the shortcut
      itself reads nothing stale; less likely than below.)
      First, the plain `ci-intro` on the Wii: test builds now log "pd:
      graphics memory of a frame changed while it was drawn" when the game
      writes into the frame being drawn (two buffers; the Wii draws far
      slower than Dolphin, which does not count memory stalls). If that
      line shows, the fix is to keep the game from starting a third frame
      before the first is drawn.
      (2026-12-11, `hw-test.sh net pd ci-intro`: the triangles are there,
      large flat dark-red ones, at frames 1310 (the lower half) and 1318
      (the upper left); Dolphin's frames have none. No "graphics memory of
      a frame changed" line, no "not a number", so that lead is out. The
      run stopped in the middle of sending frame 1318's screenshot, 45 s
      in, and nothing came after; the run before it never connected. The
      Wii was back on the Homebrew Channel later.)
      (2026-12-12, second batch, with the GPU FIFO in MEM1 and flushed:
      `ci-intro`, `ci-intro-pause` and `ci-intro-slow`, 96 frames each,
      have no stray triangles; frames 1310 and 1318 look as Dolphin's. So
      they were most likely the same damaged GPU commands as the lock-ups,
      drawn instead of stopping the GPU. The chrTick change is not needed.
      Still to see: the release build on the TV.)
- [ ] Tony Hawk's Pro Skater: "glitchy visuals" as a stage starts
      (flicker, stretched shapes, glitchy textures). One cause found
      2026-12-10, in Dolphin too: after a slow frame two frames were drawn
      into one picture (`stage-start`, frame 3712: floor and skater
      missing). Fixed; does the start of a run still flicker on the TV?
      Stretched shapes and textures not seen in the captures yet.
      And the Wii Remote + Nunchuk layout, new: A = ollie (and A),
      B = grind (and B), Nunchuk C = flip, Z = grab, the Remote's d-pad =
      the d-pad (tricks, balance), 1/2 = L/R (spin), + = Start. Does it
      play well? Do the menus still work (A/B also press C-down/C-up)?
- [ ] Network runs that stopped with no word (2026-12-11: Perfect Dark
      twice, Goemon's `play` at retrace 3540 in the fast-forward) were the
      programs locking up: the alarm takes the Wii back to the Homebrew
      Channel after 30 s without closing the connection, and the PC waited
      its 30 minutes. A lock-up now sends a report after 8 s ("n64rt
      lock-up" lines: the main loop's step and callers, a hanging send,
      the game threads), and the PC gives up after 2 minutes.
      First runs with it (2026-12-11, afternoon):
      - Goemon `play`: PASS, 17/17, median 3.7: no lock-up this time.
      - Perfect Dark `ci-intro` (with `N64RT_BIG_TRI_LOG`): the main loop
        stuck in `net_send` for 8.8 s at frame 1303 (Carrington
        Institute loading), the PC had had nothing since 8 s in; the game
        threads all waiting normally. All three Perfect Dark runs today
        went wrong on the network about there. The ROM is in memory (no
        card reads then). Suspect: something there overwrites memory the
        network uses (the same place as the stray triangles).
      - 14:31: both transfers to the Homebrew Channel broke off at 4%
        ("Error while receiving the application" on the TV, until OK). The
        Wii's Wi-Fi was losing 0-100% of packets from one minute to the
        next (ping from the PC, whose wired link lost none; the address is
        the Wii's, Nintendo's 00:23:31). Very likely behind the wedged
        connections too. `hw-test.sh net` now pings the Wii first (at most
        5% lost, waiting up to 90 s) and stops at a broken transfer instead
        of trying the next test into the error screen. For good: the Wii
        nearer the router, another Wi-Fi channel, or a USB LAN adapter.
        Two more tries that afternoon: 78-100% lost for the 90 s each time,
        so nothing was sent. The user's own USB adapter has a CoreChips
        SR9900 (0fe6:9900), not the original ASIX AX88772 an original Wii
        needs (Nintendo's RVL-015 has it). `nes` and `excite3d` still to
        run, over the network or with the card (`prepare`/`collect`).
      - A later try got both programs over, and both ran to the end with
        all 13 screenshots despite about 20 stalls each (the resume works
        on the Wii). But the screenshots came through garbled: the
        non-blocking socket made IOS answer "would block" to sends it had
        taken part of, so 2920 or 2636 bytes went again and again. Sends
        are blocking again, each waiting (at most 2 s) for room and at
        most 1 KB (checked in Dolphin). Rerun `nes` and `excite3d`.
- [x] First test batch from the card (`hw-batch.sh`, 2026-12-11): the
      launcher ran it by itself, 50 of 117 tests, and stopped at a
      `newgame` test: five "GPU did not finish" in a row, the fatal
      screen, which waited for a button. 45 of the 50 pass: BattleTanx (7),
      BattleTanx: Global Assault (4) and Diddy Kong Racing (15) all, close
      to Dolphin's fast-forward runs; Banjo-Kazooie 15 of 18, a game in
      progress 4 of 6. All five failures are GPU lock-ups the game recovered from
      (Banjo's `lair-lobby` 23, `lair-to-world` 50, `lair-statue` 2; the other's
      `level2` 1), but its `newgame` (13, then the fatal screen at
      frame 4544). The pictures still match the original's where there are
      any. Since: a test the launcher started goes back to it from the
      fatal screen (10 s) or when its main loop stops (15 s), checked in
      Dolphin.
- [x] GPU lock-ups, two fixes to try (2026-12-11): (1) the GPU's command
      FIFO was cleared through the CPU's cache and never flushed out of it,
      so after every lock-up's reset the cleared lines were written back
      over new commands (the bursts of lock-ups a few frames apart);
      (2) every game whose reports show lock-ups had the FIFO in MEM2
      (Banjo, Perfect Dark, Goemon, Turok 2 and two games in progress), those
      without in MEM1 (Diddy Kong Racing, BattleTanx 1 and 2): it is now in
      MEM1 for all. A lock-up report now also has a "FIFO check" line: the
      commands since the last finished frame parsed as the GPU reads them,
      "no command at +N" if they were damaged. Second batch (prepared
      2026-12-11): the 67 tests the first did not run, and Banjo's three
      lair tests and the other's `level2` and `newgame` again. Do the lock-ups
      stay away, and if not, what does the FIFO check say?
      (2026-12-12: all 72 ran to their end and pass against the original,
      logs clean, with not one "GPU did not finish" (the first batch had
      lock-ups in 5 of 50 tests, up to 50 in one). Every log shows the
      FIFO in MEM1. Where Dolphin has the same test's numbers, the Wii's
      are within a point of them. Logs: `wii/out/hw-logs/`, reports:
      `wii/out/<game>-wii/report.md`.)
- [ ] Network tests: the Wii crashed going back to the Homebrew Channel
      after Perfect Dark's `laptop` test, which had ended cleanly ("quit";
      2026-12-09, reset by hand). Once, so far.
- [x] Goemon's `play` locked the Wii up in the cutscene after the castle
      ("I'm taking the machine"): the card's log has "Game logic stopped"
      and then five "GPU did not finish" in a row. Rerun it: the program
      now sends its log every second and goes back to the Homebrew Channel
      by itself after a lock-up, so the log shows where it stopped.
      (2026-12-12: passes 17/17 on the Wii, log clean, no lock-up.)
- [ ] Some test programs froze before connecting to the PC, just after the
      previous one went back to the Homebrew Channel (BattleTanx
      and others): they now go back to the channel after 90 s.
      Does the next one then start normally?
- [ ] Banjo-Kazooie, BattleTanx and Diddy Kong Racing (before 16:25)
      ran in the player's 240p setting; tests now use their
      own settings. Banjo's 240p picture has 12-line black bands at the top
      and bottom, as the N64 showed its 216 lines.
- [ ] Fast-forward on the Wii (`N64RT_FF=1`, see PORTING.md): the same
      screenshots as without it, in a fraction of the time?

## Pilotwings 64 (`pw64`): run on the Wii since 2026-11-30

On the SD card since 2026-11-21 (release build of commit 361e503).

- [x] Shows in the launcher with its icon; boots to the title
- [ ] The whole PORTING.md checklist: controllers, video modes, an hour of play
- [ ] Menus: the stick moves the cursor (the game ignores the d-pad), with
      each controller type
- [ ] One flight with each vehicle, and one class above Beginner
- [ ] Bonus games and Birdman (need progress in a save; or check them later)
- [ ] Saving: finish a test, quit through the settings menu, start again, the
      file keeps its points (`pw64.sra` on the card)
- [x] Speed: flights and timers run at the original's pace (the game times
      everything by its clock, the port draws more frames per second)
      (2026-12-14, third batch: all 14 tests at Dolphin's 60 frames a second.)
- [ ] Title screen: a thin light vertical line seen once in Dolphin; is it
      there on the Wii?
- [ ] Seen 2026-11-30: lines under a lot of words, and in the first mission
      the glider glitches and has a large black spot under it. Both fixed in
      the build on the card since 2026-11-30 (checked in Dolphin): are they
      gone? Is there a soft shadow under the glider when it is low? (The
      shadow uses the frame buffer's alpha; the frame buffer switches to 6
      bits a channel for it: any banding in the sky?)
      Second try: text fixed, black shape gone, but something flickered
      quickly: likely the shadow drawn unmasked on its first frame, now not
      drawn on that frame. Still a flicker?

## Perfect Dark (`pd`)

First tried 2026-11-29: a lock-up just after launching (photo of the hang
screen). The card has a new build since 2026-11-30 (commit ce8b03b).

- [x] 2026-11-30: reaches the menu without locking up, but the graphics are
      "pretty glitchy": a lot of flicker in the opening cutscene and the
      cutscene after launching the first mission.
- [ ] Flicker in those cutscenes: gone? Frames were shown before the GPU had
      copied them out (when it was behind, the TV showed an older frame);
      they now go up only once copied. Build on the card since 2026-11-30.
      If it still flickers: is it the whole picture, or some surfaces?
      (2026-11-30, second try: still flickering; photo of the intro flyover
      showed a huge stretched triangle. Triangles through the near plane
      are now cut by the runtime, not the GPU: check the intro flyover,
      Joanna typing in the opening cutscene, and the mission 1 cutscene.)
      (2026-12-08, watching the sweep: still glitching, at one place: the
      very start of the scene of Joanna typing on the laptop, before the
      camera zooms in, the whole picture breaks up. The opening cutscene is
      also laggy: the Wii's `intro` screenshots are well behind Dolphin's
      and the original's at the same clock, and none reached the laptop
      scene. Next: screenshots every few frames, full size, from the end of
      the ship-over-the-logo shot through the start of the laptop scene.)
- [ ] Launch again a few times. The lock-up came after a GPU stall: the
      runtime then dropped the finished-task messages the game's scheduler
      waits for, so the game waited for good. Fixed (they are now held until
      there is room), and reproduced and checked in Dolphin, but the stall
      itself is not explained. If it locks up again, the hang screen and
      `pd/n64rt-log.txt` now say which thread was last running, where, and
      which task was in flight: a photo and the log, please.
- [ ] Shows in the launcher; boots to the logos without "out of memory"
      (the ROM is 32 MB: it has to fit in MEM2)
- [ ] Speed: the intro flyover and Carrington Institute at a steady frame
      rate; music and sound effects without crackling
      (2026-12-14, third batch: the frame rate matches Dolphin's in `intro` and the
      Carrington tests; crackling only by ear.)
- [ ] Speech (MP3, decoded on the CPU with minimp3): heard, in time
- [ ] Controls: the stick moves and turns in Carrington Institute; A, B, Z,
      the C buttons
- [ ] Saving: the agent file is still there after power off (`pd.sra`)
- [ ] Known in Dolphin: the name keyboard's grid lines are not drawn; light
      glare shows even through things in front of the light

## Diddy Kong Racing (`dkr`)

First tried 2026-11-29 (adventure mode, Ancient Lake). The card has a new
build since 2026-11-30 (commit ce8b03b) with fixes for what was found:

- [x] New game, file select: the file you are on is highlighted again (no
      fill rectangle was drawn, so the highlight was missing: fixed and
      checked in Dolphin)
- [x] Audio in a race (Ancient Lake): still choppy? (2026-11-30: seems okay) The mixer is now
      integer-only, which is much cheaper on the Wii's CPU
- [x] After a race, receiving the balloon: still slow? (2026-11-30: okay) Texture lookups are
      now remembered within a frame (the scene there draws the same textures
      many times)
- [x] Speed: a full race; the race clock should run at the original's pace
      (2026-12-14, third batch: every race test at Dolphin's 30 frames a second.)
- [ ] Audio: the options' mono and headphones modes; reverb
- [ ] Saving: a best time kept after power off (EEPROM), and the Controller
      Pak menu (time trial ghosts) with and without a Pak

## Elmo's Letter Adventure (`elmola`), new 2026-12-11

Boots into the first level in Dolphin, matching the original (NOTES.md).
Never run on a Wii.

- [x] `hw-test.sh net elmola boot`: needs the ROM on the Wii's card first,
      `sd:/n64wii/elmola/elmola.z64` (USA, SHA-1 97777ca0...). Do the
      screenshots match Dolphin's? Characters drawn whole (they were flat
      in Dolphin until a calling-convention fix), music and speech?
      (2026-12-14, third batch: ROM on the card; `boot` and `walk` pass against the
      original, with sound.)
- [x] The seven other levels: `moon`, `space`, `undersea`, `reef`,
      `cornmaze`, `pogo`, `ringtoss` (2026-12-24: all run on the Wii at 60
      frames a second with sound; frames differ from Dolphin's by timing).
- [ ] On the TV: the edges of hedges and corn against the sky (now blended:
      no coloured outline).

## Elmo's Number Journey (`elmonj`), new 2026-12-11

The same engine as Letter Adventure; boots into the first level in Dolphin,
matching the original (NOTES.md). Never run on a Wii.

- [x] `hw-test.sh net elmonj boot`: needs the ROM on the Wii's card first,
      `sd:/n64wii/elmonj/elmonj.z64` (USA, SHA-1 7195ea96...).
      (2026-12-14, third batch: ROM on the card; `boot` and `walk` pass, with sound.)
- [x] The seven other levels: `jetski`, `snowboard`, `hedgemaze`, `castle`,
      `park`, `bumpercars`, `machine` (2026-12-24: all run on the Wii at 60
      frames a second with sound).

## Rugrats: Scavenger Hunt (`rugrats`), new 2026-12-12

Plays all three boards in Dolphin, to the end of a game, matching the
original apart from the reference emulator's timing and random numbers
(NOTES.md). Never run on a Wii. Needs `sd:/n64wii/rugrats/rugrats.z64`
(USA, SHA-1 fb2a62f1...).

Dolphin's closer-to-the-Wii checks are clean (2026-12-13): the strict pass
(MMU, data cache, one CPU thread) on `boot play reptar zone pick win
options` and the software renderer (the Wii GPU's rules) on `play pick
zone options` give the normal runs' results, with clean logs. So a crash,
a hang or a picture that looks wrong on the Wii is something Dolphin
cannot show: note the test and the frame.

- [x] `hw-test.sh net rugrats play`: the spinner (the stick with the ring
      and the number card) must show while it spins, frames 1700-1825: it
      is drawn after a depth clear in the middle of the frame, which the
      runtime now draws on the GPU (`PLAT_ZFAR`).
      (2026-12-14, third batch: `play` passes against the original on the Wii.)
- [ ] Speech in the opening (Grandpa reading) and on the board: clear, not
      cut short, in time with the mouths.
- [x] `hw-test.sh net rugrats zone`: Tommy in another baby's zone in
      Reptar Rally, no crash. The board renderer reads through a null
      pointer there, as the original does; those reads are now skipped
      on the Wii (they would fault), so a crash there means another one.
      (2026-12-14, third batch: `zone` passes, no crash.)
- [ ] `hw-test.sh net rugrats win`: Babies Win!, the closing scene, the
      menu and the demo; and by hand, a few turns with the stick and A,
      and rumble when a Rumble Pak is given in the settings (the game asks
      for one: "Insert a Rumble Pak now").
      (2026-12-14, third batch: `win` passes; the turns by hand and rumble still to
      do.)
- [ ] By hand: Pick A Toy, the mini-game when a baby lands on another's
      square in Pirate Treasure Hunt: the toys are picked with the N64's C
      buttons (left, up, right), so check they can be reached on the
      controller you use (`hw-test.sh net rugrats pick` plays it by script).
      (2026-12-14, third batch: `pick` passes by script; reaching the C buttons is
      for a hand on the controller.)

## Jeopardy! (`jeopardy`), new 2026-12-13

Plays in Dolphin from the logos to the end of a show: the options and
their submenus, a player's avatar and name, clues, buzzing in, the answer
keyboard, Daily Doubles, Double Jeopardy!, Final Jeopardy!, the champion
(six tests, matching the original apart from the reference emulator's
timing, NOTES.md). Never run on a Wii. Needs `sd:/n64wii/jeopardy/jeopardy.z64`
(USA).

- [x] `hw-test.sh net jeopardy round`, then `final`: do the screenshots
      match Dolphin's?
      (2026-12-14, third batch: all six Jeopardy! tests pass against the original,
      with sound.)
- [ ] By hand: a clue's lockout and the time to buzz count real seconds
      (10, then 15; the game's clock rate is set in its entry, as in Wheel
      of Fortune), and the host's videos play smoothly with their voice.
- [ ] Two controllers at power-on (the game makes a player human for each
      controller present when it starts): both players buzz in and type on
      their own controller.
- [x] New tests 2026-12-20 (twoplayer, threeplayer, nofinal) in the next
      batch (`hw-batch.sh prepare jeopardy:twoplayer,threeplayer,nofinal`):
      they pass in Dolphin, strict mode included.
      (2026-12-22: all three pass on the Wii.)

## Wheel of Fortune (`wof`), new 2026-12-12

Plays in Dolphin from the logos to the credits: rounds, the bonus round,
two players, the options, the attract demo, matching the original apart
from the reference emulator's timing (NOTES.md). Never run on a Wii.
Needs `sd:/n64wii/wof/wof.z64` (USA, SHA-1 b51b2866...).

- [x] `hw-test.sh net wof round`, then `bonus`: do the screenshots match
      Dolphin's?
      (2026-12-14, third batch: all six Wheel of Fortune tests pass, with sound.)
- [ ] By hand: the wheel turns smoothly when spun (the port steps the game
      60 times a second where the N64 stepped 30), and the bonus round's
      clock counts down 20 real seconds (the game's clock rate is set in
      its entry; without that its timers ran 4/3 long).
- [ ] Sound: the music, Vanna's and the announcer's voices, the wheel's
      clicks.
- [ ] Two controllers: with one in port 2 (press a button on it at the
      title), player 2 plays on it.
- [ ] New tests 2026-12-20 (threeplayer, bonuslose, jackpot) in the next
      batch (`hw-batch.sh prepare wof:threeplayer,bonuslose,jackpot`).
      jackpot is long (about 5 minutes) and depends on the wheel stopping on
      the planned wedges: a Wii run that differs from Dolphin's from a spin
      on would point at the wheel's timing (the port steps it every retrace).

## Harvest Moon 64, Snowboard Kids, Snowboard Kids 2: runtime n64rt-2

Since 2026-12-12 these three build with n64rt-2, the runtime as every other
game had it that day: the GPU FIFO fix, left and right the right way round,
and everything else since n64rt-1 (80 commits). Their full test suites pass
in Dolphin with the same scores as on n64rt-1. The builds on the card are
of 2026-12-12; until then the card had builds of 2026-11-20.

- [ ] Each of the three: plays as before for a few minutes, sound in the
      right ear (it was swapped on n64rt-1), no lock-up.
      (2026-12-14, third batch: every test of the three passes, no lock-up, sound
      present; which ear only by ear.)

The older items below were written for the n64rt-1 builds.

- [x] Harvest Moon 64: no GPU lock-up. The card has a lock-up log from
      2026-11-13 (`hm64/n64rt-log-1.txt`, frame 1856, menu drawing), from
      before the lock-up fix (commit 853c4ca). Delete that file before
      testing, so a new one is easy to spot.
      (2026-12-14, third batch: no lock-up in its five tests on n64rt-2.)
- [ ] Every game: a few minutes each after the message queue change (one wait
      queue for all, commit 853c4ca), which changed how every game's threads
      wait
- [ ] Every game: menus and on-screen text still have the right colours
      (texture rectangles changed for Pilotwings' border)

### Perfect Dark: light glare from the GPU's depth (2026-11-21)
- [ ] In the Carrington Institute, lights glare, and the glare goes away when
      a wall or a person stands between you and the light. It reads the GPU's
      depth with `GX_PeekZ` once per frame for each light on screen: check
      that the frame rate does not drop where many lights are in view.

### Perfect Dark: menu background blur (2026-11-22)
- [ ] After pressing START at the title, the file menu's background is a
      blurred picture of the scene that was on screen (the reference matches
      with frame-buffer emulation on). Also when pausing in a mission: the
      blurred mission behind the pause menu.
- [ ] Menu title bars and dialog borders are drawn (they were missing).

### Multiplayer (2026-11-30)
Checked in Dolphin with two (and for DKR and PD, four) controllers: DKR
races, PD Combat Simulator, BattleTanx (Annihilation),
Global Assault (co-op campaign) all reach split screen with every player
moving. On the Wii:
- [ ] Two controllers (any mix of Wii Remote with Classic Controller and
      GameCube pads) in each of those: are both players' inputs theirs, and
      is the split-screen frame rate playable?
- [ ] Global Assault's menu misses very short D-pad taps in Dolphin (the
      original does too in places): does it feel normal on the Wii?

### BattleTanx: first run (2026-11-30)
On the card in `n64wii/bt1` (with the ROM as `bt1.z64`). Early: it reaches the
title, the menus and the first campaign battle in Dolphin; see
`wii/bt1/NOTES.md` for what is still wrong.
- [x] Shows in the launcher and boots to the title (2026-11-30: loads and
      plays). This build loads part of
      itself at the N64's own addresses (0x80071000 up), below the program
      at 0x80400000: if it fails to start at all, that is the first suspect.
- [ ] The "No Controller Pak" screen: is there a translucent dark blue panel
      over the lower part? The port draws one; the emulator used as the
      reference does not.
- [ ] Campaign, the first battle (Ground Zero): driving, firing, the music.
- [ ] (Build of 2026-12-04, on the card since 2026-12-05.) Enemy and
      allied tanks now move and attack (before, they stood still and the
      battle never ended). Campaign and a two-player battle: do the enemies
      come at you and fire, and does a battle end (stats screen)?

### BattleTanx: Global Assault: first run (2026-11-30)
On the card in `n64wii/bt2` (with the ROM as `bt2.z64`). Very early: in
Dolphin it reaches the title and plays the intro; menus and battles are
untested (`wii/bt2/NOTES.md`). Loads at the N64's addresses as BattleTanx
does.
- [x] Shows in the launcher and boots to the title (2026-11-30: loads and plays).
- [ ] The intro: does it look darker and hazier than you remember (it does
      in Dolphin, compared with an emulator)?
- [ ] After the 2026-12-01 build (four calls that relied on leftover
      registers now pass their arguments): music and sound effects still
      play correctly (the sound banks are loaded and relocated through
      two of them).

### Banjo-Kazooie: first run (2026-12-01)
On the card in `n64wii/bk` (with the ROM as `bk.z64`). Early: in Dolphin
the attract demos, a new game, Spiral Mountain and Mumbo's Mountain run
with clean logs (`wii/bk/tests/README.md`); saving is untested.
- [ ] Shows in the launcher and boots to the Rare logo and the title.
- [ ] A new game: the opening cutscenes, Banjo's house, Spiral Mountain.
      Are Banjo, Kazooie and the other characters drawn (they once went
      missing in Dolphin)? Do the music and voices play?
- [ ] The pause menu left open for more than ten seconds: builds before
      2026-12-24 stopped there with "The game stopped responding" (the `save`
      test covers it in Dolphin).
- [ ] Walking and jumping: does Banjo control normally, at a steady speed?
- [ ] (Build of 2026-12-01 11:20.) Pause with Start: is the scene still
      visible behind the menu (it was black before this build)? Is the
      game noticeably slow while paused (the frame is copied back from
      memory every frame)?
- [ ] SAVE AND QUIT from the pause menu, then from the file select load
      the game: does it come back where you saved (bk.sra on the card)?
- [ ] (Build of 2026-12-04, on the card since 2026-12-05.) The opening
      cutscenes' camera moves: some of their values used to arrive as
      garbage on the Wii. Do the camera pans look smooth and sensible?

### Goemon's Great Adventure: first run (2026-12-01)
On the card in `n64wii/gga` (with the ROM as `gga.z64`; build of 11:43).
In Dolphin it matches the original from the logo through the title, the
Rumble Pak notice, Choose Player, the forest intro with its dialogue and the
castle (`wii/gga/tests/README.md`). Saves go to a Controller Pak image on
the card (`gga.mpk`), created formatted on first use.
- [x] Shows in the launcher and boots to the logo and the title screen.
- [ ] Music and sound effects play (title, cutscenes).
- [ ] Start a new game: Choose Player, the forest intro with dialogue boxes,
      then the castle. Can you walk around and talk to people?
- [ ] Save at a save point, quit (Home or reset), start again: is the
      saved game in the file select?
- [ ] (build of 23:54) After the Wiseman's machine, the Edo world map: A on
      Lost'n Road enters the first place (this crashed in builds before
      23:54). Walk around in it.
- [ ] On the card ready to run: **`gga-test`** in the launcher plays the
      `newgame` test by itself (about 2-3 minutes: the title, Choose
      Player, the forest intro, the castle). Let it finish, go back to the
      launcher, bring the card back (see "Running a test on the Wii").

### Tony Hawk's Pro Skater: first run (2026-12-06)
New port (`wii/thps/NOTES.md`), on the card in `n64wii/thps` (with the ROM,
USA Rev 1, as `thps.z64`; build of 2026-12-06 20:20). In Dolphin it boots
through the notices and the logos into the attract demo, and goes through
the menus into Free Skate in the warehouse, matching the original
(`wii/thps/tests/README.md`). It runs the game in 4 MB, so it says
"Expansion Pak not found".
- [x] Shows in the launcher; the notices (A at each), the logos, the demo
      with the warehouse drawn (it was missing before 2026-12-05 17:14).
- [ ] Music and sound effects: the logo jingles, menu music, level music.
- [ ] The main menu, Free Skate in the warehouse: steering, tricks. The
      level's objects (sawhorse, plank and sawdust patches on the floor,
      box stacks) where they belong and upright, and in the wet corner a
      spray of dots off the board, not a white quad (all three fixed
      2026-12-05).
- [ ] Controller Pak: does it find one (`thps.mpk` on the card)?

### Turok 2: Seeds of Evil: first run (2026-12-05)
New port (`wii/turok2/NOTES.md`), US 1.0 ROM only (not Rev 1), at
`n64wii/turok2/turok2.z64` on the card. In Dolphin it boots through the
Controller Pak check, the legal and Expansion Pak screens, the Acclaim and
Iguana intros, the title and into the attract demo, matching the original
(`wii/turok2/tests/README.md`); the menus and a new game into the first
level match it too (2026-12-06). New
on the Wii: its code runs at the N64's own addresses through three BAT pairs
(0x200000-0x8FFFFF, 7 MB of MEM2), which only Dolphin has run.
- [x] Starts at all (a crash or black screen right away points at the
      BATs), and reaches the Controller Pak notice and the legal screen.
- [x] The Acclaim logo and the Iguana intro in 3D at full height (not
      squashed), the title, the attract demo; how smooth the demo is.
- [ ] Music and sound effects in the intros and the demo.
- [ ] Controller Pak: found (`turok2.mpk` on the card), "accessing the
      controller pak" at boot, no "damaged" message.
- [ ] Stays up for some minutes in the attract demo (memory).
- [ ] The Acclaim logo's purple light rays (fixed 2026-12-06), and the
      menu letters plain cream, without dark lines across them.
- [ ] A new game: Single, New Game, the intro cinematic, then the Port of
      Adia; walk (C-up), strafe and fire (Z); the frame rate there.
- [ ] Enemies visible, moving and attacking, in the attract demo (leave
      the title alone for 20 seconds) and in the Port of Adia (fixed
      2026-12-06: they stood invisible and never attacked).
- [ ] On the card ready to run: **`turok2-test`** in the launcher plays the
      `newgame` test by itself (about 3 minutes: the boot screens, the
      title menu, New Game, the intro cinematic, then walking, strafing
      and firing in the Port of Adia). Don't touch the controller; when the
      picture stops changing, go back to the launcher and bring the card
      back (see "Running a test on the Wii"). It uses its own Controller
      Pak file, not `turok2.mpk`.
- [x] New tests 2026-12-21 in the next batch (`hw-batch.sh prepare
      turok2:save,river,hive,boss,multi`): saving to the pak and loading
      (its own `turok2-test.mpk`), later levels by the cheat menu's warp,
      two fights, two players in split screen. They pass in Dolphin. On
      the TV, by hand, with two controllers: does the split screen keep a
      playable frame rate? (Dolphin draws both views; the Wii's GPU has
      twice the work.)
      (2026-12-22: all 12 Turok 2 tests pass on the Wii at Dolphin's frame
      rate, 15 fps in the levels, 30 in split screen. The attract demo,
      boss and ship show a hit flash or the view a few frames apart from
      Dolphin's run: when enemies strike differs, not the drawing. The
      split screen's frame rate by hand is still open.)

### Every game: left and right were swapped (fixed 2026-12-06)
In Dolphin's audio dumps every sound came out of the other side than in
the original. The runtime wrote left first; the Wii's audio DMA plays right
first (Nintendo's own DSP code writes its output right first, and Dolphin
reads it the same way), so the Wii had them swapped too. The runtime now
writes right first; Tony Hawk's left-right balance matches the original's
in Dolphin. In the builds of 2026-12-06 20:19 (every game on the current
runtime); Harvest Moon 64 and both Snowboard Kids games had them swapped
until they moved to n64rt-2 (2026-12-12).
- [ ] With headphones or the TV's balance, any game but those three: is a
      sound that should be on the left (Diddy Kong Racing: a kart passing on
      your left; Pilotwings 64: turning) on the left?

### Builds of 2026-12-03 15:26 (Banjo-Kazooie, Perfect Dark, Diddy Kong Racing, BattleTanx 1 and 2, Pilotwings 64)
Rebuilt with the runtime of 2026-12-02 (strict Dolphin passes clean): the
combiner's NOISE input drawn (was black), raw RDP triangles drawn (skies),
flat draws past the near plane kept, small off-screen images no longer
drawn on the screen's corner.
- [ ] Each still boots and plays as before (a few minutes each).
- [ ] Perfect Dark (build of 2026-12-03 19:47): outdoor skies have clouds (no pink
      stripes), and anything with static or noise effects (the shield, the
      security cameras' screens) is drawn.

### Goemon's Great Adventure (build of 2026-12-04 13:33)
- [ ] Leave the title screen alone for a minute: the attract demo (Goemon
      and Ebisumaru) plays and goes back to the title without crashing
      (it crashed before). Plays as before otherwise.

### All games on the current runtime (builds of 2026-12-04 13:33)
Banjo-Kazooie, BattleTanx 1 and 2, Diddy Kong Racing,
Goemon, Perfect Dark and Pilotwings 64 rebuilt:
2D pictures drawn at their own size (text, menus, backgrounds) are no
longer smoothed at their edges.
- [ ] Pilotwings 64: the white lines under the menu text should be gone.
- [ ] Any game: text and menu pictures look as sharp as before or sharper,
      with no new lines or seams.

### Results of 2026-12-04 (builds of 13:33)
- Pilotwings 64: no black shadow under the glider (fixed). The water in
  the distance draws with errors. Open: what it looks like (stripes,
  blocks, flicker?).
- Goemon: the attract demo plays (no crash), but some enemies' graphics
  glitch. A new game crashed after its opening cutscene had played for a
  while (no log on the card).
- Launcher: Banjo-Kazooie, BattleTanx 1 and 2 and
  Goemon were listed by folder name (no meta.xml). meta.xml added to their
  folders on the card and to their packages.
- Banjo-Kazooie: the jigsaw pieces on the loading screen are black.
- Perfect Dark: the graphics glitch when loading into Joanna at the laptop
  (the opening).

### Builds of 2026-12-04 evening (all games on the current runtime)
Found from a game's log: Dolphin starts with RAM zeroed, a Wii with
whatever the launcher left there, and the runtime cleared only part of the
N64 RAM. Its controller-read flag started non-zero and the game
waited for a read that was never started. Now all of the N64 RAM is cleared
at start (except the game's loaded data), so the Wii starts as Dolphin
does. Hundreds of variables in Banjo-Kazooie, BattleTanx 1 and 2
and Goemon were never cleared before, so other Wii-only faults may be gone
too.
- [ ] Goemon: start a new game; does the opening cutscene play through
      without a crash? Enemies drawn right?
- [ ] Banjo-Kazooie: entering a world from Gruntilda's Lair, the jigsaw
      pieces that fall away should show the world on their faces, not
      black. (Found and fixed 2026-12-05 in Dolphin: the game cuts the
      pieces' pictures from its framebuffer, which the port never wrote.
      Still there: the world shows for a moment before the black screen
      and the pieces.) Any other place with black jigsaw pieces?
- [ ] Pilotwings 64: the water in the distance. Each triangle's texture
      coordinates are now moved close to zero (a real Wii's GPU loses
      precision on large ones; Dolphin's does not). Better, the same, or
      what does it look like (stripes, blocks, flicker)?
- [ ] Any game: textures still right everywhere (the same change is in the
      runtime for all of them).

### Running a test on the Wii (from 2026-12-01)
For a problem that only shows on the Wii, a test can run there and be
compared with the original frame by frame. Claude prepares it with
`wii/tools/hw-test.sh prepare <game> <test>` (with the card in the PC).
1. Put the card in the Wii and start **`<game>-test`** from the launcher
   (not the game itself). Don't touch the controller: the test plays itself.
2. Wait until the picture stops changing for a while (a few minutes for
   most tests), then press Home / reset to go back to the launcher.
3. Bring the card back. The run is in `n64wii/<game>/test-run.log`; the
   test used its own save files, so your saves are untouched.

### Builds of 2026-12-05 (all games on the current runtime)
Two runtime changes for every game on the current runtime (not Harvest
Moon 64 or the Snowboard Kids games):
- **Rumble Pak.** Games that support it now find one and rumble the
  GameCube controller or Wii Remote. The settings menu has a "Rumble" line
  (only in those games): On, Off, and in games that save to a Controller
  Pak, "controller 1 too" (that takes the Controller Pak out). Perfect Dark
  and Diddy Kong Racing rumble on controller 1 by default.
  - [ ] Diddy Kong Racing: bumps, hits and boosts rumble; it stops when the
        race ends and when the settings menu opens.
  - [ ] Banjo-Kazooie, Perfect Dark, BattleTanx, Goemon: does
        anything rumble (taking damage, firing)? Too much or never stopping?
  - [ ] A game that saves to a Controller Pak (Goemon, BattleTanx): saves
        still work with Rumble on (controller 1 keeps its Controller Pak).
- **Screen blanking.** When a game blanks the screen (around loading and
  transitions) the Wii's output now goes black as the N64's did, where it
  showed the last picture before.
  - [ ] Banjo-Kazooie: entering a world from the Lair, no flash of the world
        before the black screen and the falling pieces.
  - [ ] Any game: no screen that stays black (a game blanking and not
        coming back would show as a black screen with sound playing).
- [ ] **Perfect Dark Wii test**: start **pd-test** from the launcher, leave it
      alone for about 3 minutes (the logos, the title, Joanna at the laptop,
      the flyover), go back to the launcher and bring the card back. Its
      screenshots of the laptop scene show what goes wrong there.


### Builds of 2026-12-05 15:35 (all games on the current runtime)
Banjo-Kazooie, BattleTanx 1 and 2, Diddy Kong Racing,
Goemon, Perfect Dark and Pilotwings 64 are now
built with `-fno-aggressive-loop-optimizations`. GCC had been cutting loops
over arrays the games use past their declared size (20 to 98 functions per
game changed). Found in BattleTanx: Global Assault, whose intro was dark: the
loop that adds the main lights stopped early. These builds include the Rumble Pak and
screen blanking changes above. The regression set (one test per game)
passes in normal and strict Dolphin with the same scores as before.
- [ ] BattleTanx: Global Assault: the intro's 3D scenes (the tanks in
      front of the brick building) are lit like the N64's, not dark.
- [ ] Any game: plays as before (a few minutes each); anything that
      changed, better or worse, is worth a note.

### Builds of 2026-12-06 20:19 (all games on the current runtime)
Banjo-Kazooie, BattleTanx 1 and 2, Diddy Kong Racing,
Goemon, Perfect Dark, Pilotwings 64, Turok 2 and
Tony Hawk's Pro Skater rebuilt with the stereo fix above (the only change
for games other than Turok 2). Harvest Moon 64 and both Snowboard Kids
games are unchanged (builds of 2026-11-20).
- [ ] Any game: sound plays as before, with no clicks or crackle (the
      audio thread now swaps each sample pair before the DMA plays it).

### Results of 2026-12-07 (builds of 2026-12-06 20:19)
- The `<game>-test` entries would not start: the launcher looked for the
  ROM as `n64wii/<game>-test/<game>-test.z64`. It now looks for the game's
  own (`n64wii/<game>/<game>.z64`); new launcher on the card.
- Turok 2: the attract demo and a new game play, but no sound at all, and
  after some minutes in the Port of Adia it stopped with "GPU lockup" five
  times in the log (frames 4647-4651). The controls (stick looks, d-pad
  moves) stay as they are for now.
- Tony Hawk's Pro Skater: into the warehouse; glitches in the picture; the
  controls feel wrong (later).
- Goemon: the opening plays; white lines across the world map and down the
  stages; it froze after a while (the log: the game's frame loop waiting
  for a frame that never came).
- BattleTanx: Global Assault: the tanks are lit right.
- Pilotwings 64: the sky is still banded.

### Builds of 2026-12-07 (all games on the current runtime)
Fixed since the runs above, each checked in Dolphin:
- [ ] Turok 2: music and sound effects (the game's audio thread waited for
      the audio interface's interrupt, which never came; the instruments
      read the wrong part of the ROM; the effects' pitch was passed as an
      integer where the library takes a float, so each played at pitch 0).
      Do the effects (gunfire, footsteps, enemies) and the music play, and
      at the right pitch?
- [x] Turok 2: if the "GPU lockup" comes back, `n64rt-log.txt` now names
      the draw the GPU stopped in (with its texture, fog and depth
      settings) and the 16 before it. Bring the card back either way.
- [ ] Goemon: plays for half an hour with no freeze. Interrupts are now
      really turned off where the game asks (they were not, and two of its
      threads could edit the scheduler's list at once and lose a client).
- [ ] Diddy Kong Racing turns interrupts off the same way
      (its own stubs did nothing): play a race, any freeze or
      stutter?
- [x] The `<game>-test` entries start (see "Running a test on the Wii";
      2026-12-07: they did, but their logs came back empty, see below).
      On the card ready to run: `turok2-test` (newgame), `gga-test`
      (stage), `pw64-test`
      (hangglider-beginner), `thps-test` (freeskate). Each one gives a
      frame-by-frame comparison with the original for the problems above
      (Goemon's lines,
      Pilotwings' sky, Tony Hawk's glitches).

### Results of 2026-12-07 afternoon (the six tests)
- All six tests ran, but every `test-run.log` came back empty: the test
  program flushed the log but never closed it, and going back to the
  launcher (which starts the launcher straight away) left the file's size at
  0 on the card. The log is now synced to the card at every screenshot and
  closed on the way out.
- `turok2-test` could not be seen in the launcher: the list ran past the
  bottom of the screen (22 folders on the card). The list now scrolls.
- One game's test locked up the GPU twice in a race (frames 1801 and
  2109, near its screenshots at 1820 and 2060): the screenshot's wait, on
  the platform's thread at a retrace, put a command into the GPU's stream
  while the game thread was in the middle of sending a triangle. The same
  could happen in every game when a retrace copied a finished frame to the
  screen while a game thread drew the next one (never in Dolphin's
  timing; the stats line now counts it). The copy now waits for the game thread's task to end,
  and the screenshot reads the GPU's sync token instead of sending a command.

### Builds of 2026-12-07 evening (all games on the current runtime)
The fixes above (the GPU stream's one writer at a time, the test log, the
launcher's list); everything from "Builds of 2026-12-07" still to check.
- [x] Launcher: every entry can be reached with Up/Down; "(n more
      below)" / "(n more above)" when the list does not fit.
- [x] The six tests again (`turok2-test`, `gga-test`,
      `pw64-test`, `thps-test`, and `pd-test`, the intro):
      each `test-run.log` on the
      card has data afterwards (it is synced at each screenshot, so
      stopping early keeps what came before).
- [x] Turok 2: a GPU lockup's report now names the draw it stopped in.
      (2026-12-12: no lock-up in its 4 tests to report.)

### Results of 2026-12-07 evening (the seven tests, `wii/out/<game>-wii/`)
Every log came back with data. On the Wii the pictures match Dolphin's runs
of the same tests frame for frame, with no GPU lock-up in any of them:
turok2 newgame 2.6 / 6.8 (Dolphin 3.1 / 6.4), thps freeskate 4.1 / 21.4
(12.8 / 73.7), pd intro 19.7 / 36.0 (21.1 / 44.6), pw64
hangglider-beginner the same per frame (the flight
diverges from the original in both: the original's glider has landed when
the port's still flies). Goemon's run was quit before its first screenshot
(frame 14800); Pilotwings' and Perfect Dark's before their last ones. So
the picture problems seen on the Wii (Goemon's white lines, the skies,
Tony Hawk's glitches) are either the port's in Dolphin
too, or in scenes these tests do not reach: a photo of each says which.
- The launcher's list did not move with the Wii Remote's d-pad with a
  Nunchuk in (the launcher read the expansion as none and took the remote
  for one held sideways). It now reads it as the games do, and the
  Nunchuk's stick (and the Classic and GameCube sticks) move the list too,
  repeating while held.
- [ ] Launcher: with the Nunchuk in, the d-pad and the stick move the list.

### What the evening's frames say (2026-12-07)
- Goemon: Dolphin draws no thin lines anywhere in the five tests (checked
  frame by frame against the original), so the white lines are the Wii's
  GPU's own. [ ] Run `gga-test` again and leave it about 7 minutes (its
  first screenshot, the world map, comes after about 4).
- Pilotwings 64: the Wii's sky gradient matches Dolphin's and the
  original's in the test frames (no banding there). [ ] A photo of what
  looks wrong with the sky, and where.
- Tony Hawk's Pro Skater: the Wii's warehouse frames match the original's
  better than Dolphin's (diff 4.1). [ ] A photo of a glitch.


### The photos of 2026-12-07 evening, and the builds after them
- Pilotwings 64 (pause menu over Holiday Island): a faint diagonal line
  across the sky from the top of the screen to the horizon, and white
  stepped streaks along the horizon over the sea. Goemon (paused in a
  stage): a dashed white line straight down from the score through the
  ground to the status bar. The lines run along shared edges of big
  triangles (the sky's, the ground's) that reach behind the camera. The
  runtime cuts those at the near plane itself, and the cut point on an edge
  two triangles share was worked out from opposite ends in each, so the two
  came out a rounding apart. Dolphin closes such a gap; the Wii's GPU
  shows it. The cut is now the same in both, and triangles reaching far
  past the screen's sides are cut too, off screen, so the GPU never clips.
  Dolphin's pictures are unchanged (regression set, normal and strict).
- [ ] Pilotwings 64: the diagonal line in the sky gone? The streaks along
      the horizon: gone, or still there (then a photo of them alone, flying
      level over the sea)?
- [ ] Goemon: the dashed line under the score, and the white lines across
      the world map and down the stages, gone?
- [ ] Any game: no new gaps or flicker along the screen's edges.
- 2026-12-08: the streaks along the horizon were most likely the sea
  itself. From high up, Pilotwings' sea lies past the far plane, where
  Fast3D (its microcode) cuts triangles; the runtime had stopped cutting
  there for the F3DEX2 games and drew the sea's huge triangles in pieces
  across the sky, with light strips and stepped edges at the horizon. It
  showed in Dolphin too, once a test flew high (`sea-high`, the rocket
  belt to 660 m). Fast3D games cut at the far plane again: the sea now ends
  in a clean line, and from higher up the sky shows, as in the original.
- [x] Pilotwings 64: fly high (rocket belt, hold A) and look out to sea: a
      clean edge where the sea ends, no dark shapes or streaks in the sky.
      The Wii's frames of `sea-high` (2026-12-08, over the network) show it
      as Dolphin does: the sea ends in a clean line at 208 m, sky only at
      630 m. The later frames differ by the clouds' drift (a few hundredths
      of a second of timing), nothing else.
- [x] Perfect Dark, Diddy Kong Racing (also Fast3D): nothing
      far away missing that was there before (long views: the race
      tracks). Over the network, 2026-12-08: `dkr race-2p` 8.8/33.8 (6.9/39.2),
      `pd menus` 7.7/15.0 (4.8/20.5). The frames that differ from Dolphin's
      are timing (a fly-by, a health bar shown at a
      different moment); the far scenery and tracks are all there.

## Fog, light and near walls (2026-12-24, night; builds on the card)

- [ ] Perfect Dark: the gun and people darken with the place (Extraction's
      start, in the dark; Infiltration's shadows), no stray triangles when
      standing right against a wall.
- [x] Perfect Dark: with night vision or a scanner on the frame rate holds
      (each picture row is its own draw): 30 on the Wii, 2026-12-25.
- [ ] Perfect Dark: being hit blurs the picture (no blue or black sheet over
      it).
- [ ] Pilotwings 64: landing and walking past buildings, no stray triangles
      or black pieces close to the camera (its near clipping changed).
- [x] Diddy Kong Racing: Tricky's second race starts and runs (it froze in
      the music player), 2026-12-25.
- [ ] Diddy Kong Racing: the waterfall and cave tunes play.
