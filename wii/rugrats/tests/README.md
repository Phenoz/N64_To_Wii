# Rugrats: Scavenger Hunt: test coverage

The scripts that check the port against the original
(`wii/tools/run-tests.sh rugrats <script>`). See `PORTING.md`, step 4.

The test clock is the main loop's game step count (`tick_addr` in
`game.conf`, 20 steps a second), so script frames are game steps. Every
run starts without save data.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | the logos, the title, the opening cutscene (Grandpa's book), START through the first menus | `boot` | passes, log clean; see below |
| Board game | the menus with A and START (New Game, Angelica's Temple, the small board, Tommy alone), the intro cutscene skipped, the rules screen, the Spin menu, a spin with A (the spinner drawn after a depth clear) and Tommy's move, then the stick on the board: turning (the camera swings round) and walking a space each way | `play` | passes, log clean, median difference 2.5 (worst 9.8) |
| Board game | Pirate Treasure Hunt with Chuckie as a computer player: the intro, the rules, a spin, Tommy's step (steps left poked to 1), the landing with A, Chuckie's whole turn and Tommy's next spin | `pirate` | passes, log clean, median difference 4.7; see below |
| Board game | Reptar Rally with three computer babies: the intro, the rules, a spin, Tommy's step onto Find a key!, the rainbow key and the zone choice, the three computer turns and Tommy's next spin | `reptar` | passes, log clean, median difference 15.9: Tommy's turn matches (1500-2600), the computer turns after it do not; see below |
| Board game | Reptar Rally with the wandering figure on Tommy's next square: Moving To Nearest Entry, the computer turns, Tommy in another baby's zone | `zone` | passes, log clean, median difference 4.7; the zone matches (2950-3550, 2.3-4.1) |
| Board game | a long game of Reptar Rally: nine thousand steps with the stick and A pressed in a mixed order: some eight rounds of Tommy and the three computer babies, all four zones, whammies, things slung at a baby, Player Status, Lock Baby Item, the wandering Reptar | `rounds` | passes, log clean (2026-12-28), median 78: the games part at the first computer turn (the random numbers), so it is looked at, not compared: every kind of square, card and screen it reaches looks as on the other side |
| End of a game | Angelica's Temple: Tommy's statue pieces poked found, the landing, Babies Win!, the closing scene, the Game Setup menu, the demo after 600 idle steps | `win` | passes, log clean, median difference 5.7; see below |
| Mini-game | Pick A Toy in Pirate Treasure Hunt: Chuckie set onto Tommy's square and onto controller 2, the landing, both picking with the C buttons, the toys' fight, Winner! and the cookies, back to the board | `pick` | passes, log clean, every frame matching (median 3.0, worst 8.9) |
| Board game | Angelica's Temple on the medium board: the spin, Tommy walking the room (steps left set to 9) | `medium` | passes, log clean, every frame matching (2.5 / 6.0) |
| Board game | the same on the large board | `large` | passes, log clean, every frame matching (2.5 / 6.0) |
| Options | the Options page, Hidden Squares switched on, the credits to their end, back to Game Setup | `options` | passes, log clean, every frame matching (6.3 / 6.5) |
| Board game | a toy card: steps left set to 0 on Angelica's Temple's start square (Trade For A Toy Card), A, the card for 6 cookies, the computer characters' turns | `trade` | passes, log clean, median 15.2: the trade matches; the computer turns after it do not (see below) |
| Board game | Hidden Squares on, two human players (Chuckie on controller 2): both turns, the spins, the steps, the squares they land on | `twoplayer` | passes, log clean (2026-12-25); the menus match, the board does not (the spin and the squares come from the random numbers: another square, another event) |

The game has no save data (no Controller Pak or EEPROM code).

Known differences from the original:
- Input reaches the game one step earlier in the port than in the
  original's run (`NOTES.md`, "Test alignment"), so what follows a press
  runs a step ahead. Slow scenes don't show it; the camera pulling back
  right after the spin does (frames 1830-1845, difference 20-28), and
  `play` has no shots there.
- Cutscenes run ahead in the original: the reference emulator's retrace
  is about 3.5% too long by the CPU's clock, and the game moves its
  animations on by the clock (`NOTES.md`). `boot`: the opening from frame
  1100 (Grandpa lowers his book earlier; 1400 and 1500 differ by 52-54);
  `pirate`: the intro, frame 1500; `reptar`: the intro, 1450;
  `win`: Babies Win! and the closing scene, 2700-3800.
- Computer players' turns differ: the game's second random number
  generator moves on once per main-loop message, and the original's run
  gets an extra retrace now and then, so the computer babies take other
  routes and find other things (`pirate` 2650-3100, `reptar` 2650-3550,
  `zone` 2400-2900, `trade` from 2325, `win`'s demo, 4700-6200). The turns after them line
  up again where the board looks the same (`pirate` from 3150, `zone`
  from 2950). Where the same generator decides what Tommy meets, the
  tests set it to the original's choice on both sides: Reptar Rally's
  wandering figure (`D_800581D0`), the key square's offer (`D_800B9290`).
- `win`'s caption "DEMO MODE" blinks every 10 steps and the two runs are
  a step apart, so the shots every 100 steps catch it on one side only.
- Not compared yet: see the table; nothing on the Wii itself. The strict
  pass (`boot`, `play`, `reptar`, `zone`, `pick`, `win`, `options`) and the
  software renderer (`play`, `pick`, `zone`, `options`) give the same
  results as the normal runs (NOTES.md, 2026-12-13).

Strict and software-renderer passes (2026-12-19): every test (11) passes with `N64RT_STRICT=1`, logs clean; `play` passes with `N64RT_GPU=sw` (43 screenshots, diff 2.9 / 10.3).
