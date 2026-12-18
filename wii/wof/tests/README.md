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

Not covered yet: three human players; the Free Spin, Bankrupt and Lose a
Turn wedges; the jackpot round for a human player (computer players play
one in `attract`); losing the bonus round; a 3- or 4-puzzle game played
to the end.
