# Elmo's Letter Adventure tests

| test | covers |
|---|---|
| boot | the logos, the title, START through the level menu into the first level (Sesame Street) |
| walk | the first level with the stick and A: the opening talk, Elmo turning and then walking about the street, the camera following |
| moon | the moon: Elmo in the moon buggy, Grover (level 13) |
| space | space: Elmo in the rocket, Grover in the flying saucer (level 14) |
| undersea | under the sea: Elmo diving, Ernie in the submarine (level 15) |
| reef | the second undersea level: seaweed, fish, jellyfish; a letter picked up (level 16) |
| cornmaze | the farm's corn maze on foot, Big Bird (level 17) |
| pogo | the garden on the pogo stick, Big Bird; a letter picked up (level 18) |
| ringtoss | the bonus game: spell the word by throwing letters (a wrong one: a try lost) (level 19) |
| level-end | a level won: the pogo garden with eleven of its twelve letters counted already (800ACBA0 poked), the twelfth picked up; the end, and the bonus game it leads to (2026-12-25: passes, log clean; the bonus word is another, a random one) |

Known differences from the original: at frame 1000 the port is a little
ahead in a logo fade (difference 18.8); everything after matches closely. In `walk`, Elmo's turn runs a few frames apart
(frames 2800-2900, about 10).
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

Strict and software-renderer passes (2026-12-19): every test (2) passes with `N64RT_STRICT=1`, logs clean; `walk` passes with `N64RT_GPU=sw` (26 screenshots, diff 3.9 / 11.1).
