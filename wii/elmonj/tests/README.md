# Elmo's Number Journey tests

| test | covers |
|---|---|
| boot | the logos, the title, START through the level menu into the first level (Sesame Street) |
| walk | the first level with the stick and A: the opening talk (its voice clip hands Elmo over), Elmo turning and walking about the street to Cookie Monster, the camera following |
| jetski | the chocolate river on the jet ski, Cookie Monster in the balloon (level 5) |
| snowboard | the snow hill on the snowboard, Cookie Monster in the balloon (level 6) |
| hedgemaze | the hedge maze on foot, the Count (level 7) |
| castle | the Count's castle on foot (level 8) |
| park | the park on foot, Ernie (level 9) |
| bumpercars | the bumper cars, Ernie (level 10) |
| machine | the bonus game: feed the number machine the right count (level 11) |
| level-end | a level won: the bumper cars with eleven of the twelve right numbers counted already (800ACFB0 poked), driven round until the next is taken (a number is taken with A or B, close to it); Elmo's dance, and the number machine it leads to (2026-12-25: passes, log clean, median 2.3; the drive itself differs by timing) |

Known differences from the original: at frame 1000 the port is a little
ahead in a logo fade (difference 18.8), as in Letter Adventure; the level
matches closely (Elmo's idle pose a few frames apart).
The reference runs with `CountPerOp=1` (`ref_set` in game.conf; NOTES.md):
without it the original handed Elmo over 70 steps early and walked where
the port only turned.
The seven level tests load their level in place of the first one, with the
random numbers set the same on both sides, and steer about with the stick,
A and B. The opening matches (frames 2450 and 2590 under 6.5; Number
Journey's `park` 12.9, Ernie's pose). From the first steering on the scores are high and
don't mean a fault: the opening talk ends on a real-time clock, 3 to 17
steps apart on the two sides, so the same stick at the same frame leads
elsewhere. Followed step by step, Letter Adventure's `moon` buggy and Number
Journey's `snowboard` moved the same to the last bit until the first
input that came at a different point of the run. Look at the pictures for
these, not at the scores. `clockticks`: the scripts count the game's own
steps (without it `undersea` was 126 steps out, the emulated N64 reading the
controller less than once a step there).
The usual reference (Glide64) draws hedges and walls blocky; the N64 does
not (`REF_GFX=angrylion`), and the port matches the N64.
There is no saving to cover: nothing in the game calls the library's
EEPROM or Controller Pak functions.

Strict and software-renderer passes (2026-12-19): every test (2) passes with `N64RT_STRICT=1`, logs clean; `walk` passes with `N64RT_GPU=sw` (26 screenshots, diff 3.3 / 8.6).
