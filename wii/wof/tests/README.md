# Wheel of Fortune tests

Frames are the game's retraces (`tick_addr`, game.conf). Its logic steps
take as many retraces as they need and scale their motion by the count
(`D_800B96B4`). The port steps 60 times a second throughout. The original
steps 30 times a second in play (the wheel, the stage) and 60 on the letter
board and in the menus.

| test | covers |
|---|---|
| boot | the Nintendo and GameTek logos, the legal screen, the title (PRESS START), START into the player menu, A (On with the show) into the first round's opening (the stage, Vanna at the puzzle board, the contestants) up to the first turn |
| round | a round of play: Spin, the wheel spun with A ($400), S picked on the letter board (two: $800), Buy a Vowel: E ($550), Solve: UNDERPASS typed in letter by letter and accepted; the second round (LANDMARK) opens with the computer players' turns (a spin, R called) |
| bonus | the bonus round after a one-puzzle game: the first puzzle won as in `round`, RSTLNE given, D P W and the vowel O picked, WOODPILE solved against the 20-second clock ($25,000), the credits on the puzzle board, back to the title |
| attract | the title left alone (the wheel and logo, the fly-through to the wheel, PRESS START), the attract demo after 12 seconds (computer players in a jackpot round), back to the title after 30 seconds, a second demo on the night stage, START out of it into the player menu |
| options | the main menu's options: Set Skill Level (to Easy), Set Game Length (Full Game to 5 puzzles), Change player information (player 1 to Computer: three computer players), back each time, then On with the show: the opening and the computer players' first turns (spins, T called) |
| players | two human players (controller 2 present: the player menu gives it to player 2): player 1 spins and calls G (not in the puzzle), the turn passes to player 2, who spins, calls S and solves UNDERPASS with controller 2; the second round opens with player 2's turn |
| threeplayer | three human players (controllers 2 and 3 shown at the title): player 1 spins $400 (S) and $300 (N), then Lose a Turn; player 2, with controller 2, Bankrupt; player 3, with controller 3, $400 and D |
| bonuslose | the bonus round lost: as bonus up to D P W and O, then nothing typed: the 20-second clock runs out, Vanna and WOODPILE revealed, back to the title |
| jackpot | three human players through three puzzles: player 1 spins, calls S, solves UNDERPASS; player 2 opens round 2 and solves REDWOOD NATIONAL PARK; player 3 opens the jackpot round with four spins ($800, Free Spin, $400, the jackpot), calls S L P C, solves POCKET FULL OF POSIES and wins the jackpot ($6,200); round 4 opens |
| freespin | the Free Spin token used: jackpot's third round, then a letter that is not in the puzzle (B): FREE lights up, A keeps the turn, a spin ($900) and C follow |
| threebonus | a three-puzzle game to its end by three human players: the puzzles as in jackpot, the winner's total, the bonus round by player 3 with controller 3 (WOODPILE solved, $25,000), the total of $33,600, the credits, back to the title |
| fullgame | a full-length game (4 puzzles) by three computer players, each round to its end, then the title and its demos. Port only: their turns are drawn at random at moments the clock decides, so no two runs play the same game |

## Known differences from the original

- The show's load: after On with the show the original draws nothing for
  about 210 frames (1110-1324 in `boot`) while it loads; the port loads at
  once and is that far ahead through the opening. Scripts press at moments
  where both sides wait (the first turn: the original reaches it at about
  1900, the port at 1700). The title also starts 26 frames sooner in the
  port (the logos' loads), so its fly-through and demo do too.
- Random numbers: the wheel's clicks draw guRandom once per game step while
  it turns, so the two runs' seeds part after every spin. The scripts set
  the seed (`poke ... xseed.0`) before each puzzle is drawn and before each
  spin. A spin's speed is 100 + guRandom() % 40 at the A, plus
  guRandom() % 10 when the wheel starts turning. The original draws once
  more between the two (a click as the wheel is pulled back), the port
  does not. Consecutive numbers alternate odd and even, so the two speeds
  always differ by an odd amount: the seeds are chosen so that both land on
  the same wedge (`peek ... 800beda8`). The wheel then rests a degree or
  two apart, which its close-ups show (scores 11-26 while it is on
  screen). The computer players' later spins drift apart.
- Timers in seconds (osGetTime: the attract demo's 30 seconds, the idle
  pause after 30 seconds without input, the bonus round's 20-second clock)
  last about 10% more frames in the original's emulator, which counts the
  CPU clock slow: the demo is 1937 frames there and 1765 in the port, about
  30 seconds at 60 frames a second.
- The confetti when a puzzle is solved and when the bonus is won
  (`func_800345E8`) spawns once per game step for 50 steps: in the port it
  lasts half as long as in the original at 30 steps a second, at twice the
  rate. Its particles move per retrace on both sides.
- Waits the game counts in steps, as retraces divided by the step's
  retraces when the wait starts, last longer in the original when it
  slows down during them: the bonus win's 320 retraces before the credits
  (`func_8002BE84`) take about 420 there (Vanna's clip ends at about
  9510, in the port at 9410), so `bonus` differs from 9425 on.
- PRESS START's and the menu cursor's blink phase.

## Sound

`AUDIO=1 wii/tools/run-tests.sh wof round` (2026-12-20): the port's sound
against the original's, window by window (`audio.txt`, `audio.png`). The
same sounds at the same moments (the logos' jingle, the show's music and
audience, the voices, the wheel's clicks); in the windows that match in
time the loudness is within 0.8-1.3 times the original's and the tone the
same (between 45 and 75 seconds: 96.8% of the sound below 3 kHz in the
original, 96.5% in the port; the port's 32 kHz output adds 0.02% above the
original's 11 kHz). The windows marked are timing: the original loads the
show for about 3.5 seconds in silence (15-20 s) where the port plays on,
so the opening's sounds come about 2.6 seconds sooner in the port, and
from the solve on the two drift by up to a second.

## Where the wheel stops

The scripts pick each spin's wedge with its seed. The wheel turns about
speed * speed / 60 degrees (`func_8000FC3C`; the slowing, 0.5 a retrace,
fitted to the stops measured, the port stepping it every retrace and the
original every two). Speeds: 100 + guRandom() % 40 + guRandom() % 10, the second
draw being the seed's 2nd number in the port and its 3rd in the original,
so the port's speed is always odd and the original's even, at most 148.
The wedge under a player's pointer is (the wheel's turn - 133, 157 or 180
degrees for players 1, 2 and 3) / 15 (`D_800581F0`, `func_80009108`);
the wedges' values per round are `D_8004B860`.. (0: Bankrupt, 9: Lose a
Turn in rounds 1 and 2; round 3 has the jackpot at 5 and Free Spin at 8).
The wheel starts the show at 0 and each round at a fixed turn (round 2 at
about 88 degrees, round 3 at 235-240 degrees) whatever it ended on. The model put
every spin tried so far on the same wedge on both sides, within the same
5 degrees (`peek ... 800bedf8`, the angle / 5). `D_800BEDA8` is the wedge at
the pointer of the player whose turn it is: read after the turn passes, it
is the next player's.

Solve and Buy a Vowel are refused at the start of a round (`D_800B9D00`,
`D_800B9CFC`), until a letter is called or the turn passes.

The original falls behind the port over a turn of several spins (its
letter board opens later after a long spin): jackpot leaves 1600 frames
per spin and presses its letters 850 frames after the spin.

When a computer player has the most money, there is no bonus round: the
presenter gives the winner's total and the title follows. The original does
the same (its own run of `fullgame`, looked at 2026-12-26). So the bonus round
needs a human winner (`bonus`, `threebonus`).

Not covered yet: a 5-puzzle game.

Strict and software-renderer passes (2026-12-19): every test (8) passes with `N64RT_STRICT=1`, logs clean; `round` passes with `N64RT_GPU=sw` (42 screenshots, diff 3.1 / 41.6). Frame 6500 is the same frame apart from the original under both renderers (41.4, 41.6): not a GPU difference.
