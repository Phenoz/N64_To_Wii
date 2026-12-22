# Elmo's Number Journey tests

| test | covers |
|---|---|
| boot | the logos, the title, START through the level menu into the first level (Sesame Street) |
| walk | the first level with the stick and A: the opening talk (its voice clip hands Elmo over), Elmo turning and walking about the street to Cookie Monster, the camera following |

Known differences from the original: at frame 1000 the port is a little
ahead in a logo fade (difference 18.8), as in Letter Adventure; the level
matches closely (Elmo's idle pose a few frames apart).
The reference runs with `CountPerOp=1` (`ref_set` in game.conf; NOTES.md):
without it the original handed Elmo over 70 steps early and walked where
the port only turned.
Not covered yet: the number games, the other levels.

Strict and software-renderer passes (2026-12-19): every test (2) passes with `N64RT_STRICT=1`, logs clean; `walk` passes with `N64RT_GPU=sw` (26 screenshots, diff 3.3 / 8.6).
