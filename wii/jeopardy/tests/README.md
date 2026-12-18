# Jeopardy! tests

| test | covers |
|---|---|
| boot | the legal text, the Nintendo 64 and GameTek logos, the title and the options menu, with music; no input |
| options | the six submenus of the options menu, a setting changed in each, Player 1's avatar and name, a setting kept, the show with the new name |
| round | a show from the menu: the board flying in, the host, the six categories, a clue picked, the lockout, buzzing in, the answer keyboard and its suggestion line, the pause, a right response and its score |
| dailydouble | a Daily Double: the wager screen and keypad, the clue with the keyboard at once, a wrong response, the correct one shown and the wager taken off |
| double | the end of a round (the last clue unanswered), Double Jeopardy!'s introduction and categories, the lowest score picking, a computer player buzzing first, typing its response and picking the next clue |
| final | Final Jeopardy!: the wager, the response typed, the podiums' responses and wagers, the correct response, the final score, the champion, the host's goodbye and the menu after the show |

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
lists the values the tests reached: 55 of the 78 named (2026-12-13).

Covered: everything in the table above. Not covered yet:

- Two or three human players: the game makes a player human for each
  controller present at power-on, and the tests have one.
- A show where nobody ends Double Jeopardy! above $0 (no Final Jeopardy!).
- Choosing from the menu after the show (Continue With Same Settings,
  Configure New Game, Quit): final shows it, nothing picks.
- What the settings change in a show (exact spelling, no correct response
  shown, the computer players' skill, the questions' difficulty), beyond
  the categories drawn.
- The answer time running out with a player at the keyboard.
