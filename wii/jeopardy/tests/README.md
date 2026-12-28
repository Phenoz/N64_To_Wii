# Jeopardy! tests

| test | covers |
|---|---|
| boot | the legal text, the Nintendo 64 and GameTek logos, the title and the options menu, with music; no input |
| options | the six submenus of the options menu, a setting changed in each, Player 1's avatar and name, a setting kept, the show with the new name |
| round | a show from the menu: the board flying in, the host, the six categories, a clue picked, the lockout, buzzing in, the answer keyboard and its suggestion line, the pause, a right response and its score |
| dailydouble | a Daily Double: the wager screen and keypad, the clue with the keyboard at once, a wrong response, the correct one shown and the wager taken off |
| double | the end of a round (the last clue unanswered), Double Jeopardy!'s introduction and categories, the lowest score picking, a computer player buzzing first, typing its response and picking the next clue |
| final | Final Jeopardy!: the wager, the response typed, the podiums' responses and wagers, the correct response, the final score, the champion, the host's goodbye and the menu after the show |
| twoplayer | two human players (a second controller at power-on): player 2 buzzes in and types with controller 2, controller 1 cannot move player 2's cursor, player 2 picks with controller 2, player 1 buzzes in and answers wrong, the correct response, player 2 picks again |
| threeplayer | three human players: player 3 buzzes in with controller 3 and lets the 60-second answer clock run out, nobody else buzzes, the correct response, player 1 picks again |
| nofinal | Double Jeopardy!'s last clue with nobody above $0: "Sorry, no human players qualify for Final Jeopardy!", the menu after the show, Continue With Same Settings: a second show and its categories |
| configure | the same end of a show, then Configure New Game: the options menu again, Exact Spelling set there, On With The Show, the second show's host and categories |
| quit | the same end of a show, then Quit: the board dims, the credits roll over it, then black |
| exact | Exact Spelling Required and Does Not Display Correct Response set before the show; HERSHY typed for HERSHEY is wrong, -$200; the others may still answer |
| loose | Loose Spelling Accepted: HERSHY typed for HERSHEY is right, +$200 |
| hard | the computer opponents on Easy; Easy, Average, and Expert Questions: other categories and clues, nobody buzzes, the correct response shown |

Every test that starts a show seeds the game's random numbers and sets the
countdowns of the two tasks that run every few steps (NOTES.md, "Against
the original"): without them the port draws other categories than the
original's from the third on, and differently from run to run. The pokes'
variables are named in game.conf (`addr=`).

## Results (2026-12-13, Dolphin)

| test | screenshots | median / max difference | frames that differ, and why |
|---|---|---|---|
| boot | 12/12 | 0.6 / 3.5 | none |
| options | 24/24 | 2.8 / 25.5 | 4850-5450: the host's introduction, the port about 40 frames ahead |
| round | 33/33 | 2.0 / 32.1 | 3000-3900: the categories, the port 40 to 80 frames ahead |
| dailydouble | 18/18 | 3.2 / 4.5 | none |
| double | 16/16 | 1.4 / 28.1 | 7000: the categories, the port ahead; 5960 (8.8) and 8480 (28.1): the clue's time and the buzzers, timed by the clock |
| final | 45/45 | 3.3 / 45.9 | 5900: the clue's time, timed by the clock; 9250: the results, the port ahead |

Strict (`N64RT_STRICT=1`): round and final, the same as above. Software
renderer (`N64RT_GPU=sw`): boot, 12/12, 1.0 / 5.2.

Why the port runs ahead or behind there (NOTES.md, "Against the
original"): the reference emulator still takes a few longer steps while the
board flies in, its reveal of the categories takes 4% longer, and its
seconds are 57.7 retraces against the port's 59.94, so what the game times
by the clock ends about 4% sooner in frames there.

## Coverage

The game's state variables are in `../states.h` (game.conf `state=`); the
tests log them with `watch` lines. `wii/tools/state_coverage.py jeopardy`
lists the values the tests reached: 56 of the 78 named (2026-12-20; 55 on 2026-12-13).

Covered: everything in the table above. Not covered yet:

- The computer opponents on Expert, and Easy & Average Questions (the two
  settings in between; `hard` covers the ends).

Strict and software-renderer passes (2026-12-19): every test (7) passes with `N64RT_STRICT=1`, logs clean; `round` passes with `N64RT_GPU=sw` (33 screenshots, diff 2.1 / 32.2). Frame 3900 is the same frame apart from the original under both renderers (32.1, 32.2): known before, not a GPU difference.

Players (2026-12-20): the game makes a player human for each controller
present at power-on (`func_80008234`: `D_800580DC`, one word per player, 1
for a computer player; `D_800580F8`, the count; `D_800DDF98`, each player's
controller). A test makes controllers 2 and 3 present by using them (a
`stick` line at frame 1); both sides then have the same players (the tests
`peek` the three tables). After a clue's clock-timed waits the computer
player's random draws part between the two sides (in the original it buzzed
in after player 1's wrong answer, in the port it did not): twoplayer seeds
again at player 2's pick, as double does.

| test | screenshots | median / max difference | frames that differ, and why |
|---|---|---|---|
| twoplayer | 48/48 | 2.0 / 34.5 | 3000-3900: the categories, as round |
| threeplayer | 39/39 | 4.3 / 49.4 | 3000-3900 as round; 8900 and 9500: the answer clock and the results, timed by the clock (the original's seconds are shorter) |
| nofinal | 28/28 | 2.3 / 34.3 | 7900-9500: the second show's board flying in and its categories, the port ahead as in round |

The three pass with `N64RT_STRICT=1` too, with the same scores (2026-12-20).

Settings and the menu after a show (2026-12-26):

| test | screenshots | median / max difference | frames that differ, and why |
|---|---|---|---|
| configure | 19/19 | 4.6 / 32.0 | 8700, 9700-10300: the second show's board and categories, the port ahead as in round |
| quit | 18/18 | 1.4 / 9.1 | none; from 9400 on black on both sides, for as long as looked (2200 frames): the original has to be switched off there |
| exact | 21/21 | 4.3 / 49.0 | from 6570: a computer player buzzes in after the wrong response at another moment, and right in the port, wrong in the original (random draws after a clock-timed wait) |
| loose | 16/16 | 2.0 / 4.5 | none |
| hard | 24/24 | 1.9 / 32.0 | 3400-3800: the categories, the port ahead |

The menu cursor blinks every 5 steps, so screenshots 10 frames apart all
catch it lit, or all dark: configure takes two at an odd frame.
