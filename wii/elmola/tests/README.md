# Elmo's Letter Adventure tests

| test | covers |
|---|---|
| boot | the logos, the title, START through the level menu into the first level (Sesame Street) |
| walk | the first level with the stick and A: the opening talk, Elmo turning and then walking about the street, the camera following |

Known differences from the original: at frame 1000 the port is a little
ahead in a logo fade (difference 18.8); everything after matches closely. In `walk`, Elmo's turn runs a few frames apart
(frames 2800-2900, about 10).
Not covered yet: the letter games, the other levels.

Strict and software-renderer passes (2026-12-19): every test (2) passes with `N64RT_STRICT=1`, logs clean; `walk` passes with `N64RT_GPU=sw` (26 screenshots, diff 3.9 / 11.1).
