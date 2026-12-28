# Hot Wheels Turbo Racing tests

| test | covers |
|---|---|
| boot | the logos to the Controller Pak notice |
| menus | the Controller Pak notice (A), "Not Found": Yes, the title (START), the main menu, Race! to the loading screen and its tip |
| race | as menus, then the load, the intro skipped (A held), the countdown and a lap and a half of Desert with A held |
| race-finish | an exhibition race to its end: the finish, the cars' times, back to the main menu, Race! again and the next start. One lap, the first checkpoint its finish line (poked on both sides), so it takes 20 seconds. Passes, log clean (2026-12-28); the same steps on both sides, the cars' times differ as the races do |
| save | the pak notice with a pak: "Hot Wheels Note Not Found. Create Note?" Yes; the title; Sign In; the name keyboard (A, B, DONE): the profile saved to the pak |
| twoplayer | as race, with player 2 joining (START on controller 2): the split-screen race |
| signin | the pak `save` ends with (`pak from save`): the profile "AB" loaded at start-up, the main menu at once, Sign In with "AB" filled in, C added, DONE (saved again), the main menu with "ABC". Run `save` first |
| practice | Practice (three DR on the mode line: the first is not taken), the lone car on Desert against the clock |
| airtime | Practice Airtime (four DR), the run with its stunt score |
| modes | the mode line (Exhibition Race, Hot Wheels Cup, Practice, Practice Airtime) cycled with the D-pad; the Hot Wheels Cup's screen (Round 1 of 6) and its first race |
| cup-finish | the Hot Wheels Cup's first race to its end, shortened the same way: the times, Current Standings with the points, the password, "Round 2 of 6", the second round's load and race. Passes, log clean (2026-12-28); the same steps on both sides, the places (and so the points and the password) differ |
| track-01 ... -06, -08, -09 | the race of `race` on each of the game's eight tracks (slots 7 and 10-12 of its table are empty, and choosing one crashes the original too), written by `gen_tracks.py` |

The reference runs use mupen64plus's interpreter, the Expansion Pak off and
one count per instruction (game.conf `ref_set`, `ref_rom_set`; NOTES.md).

Known differences from the original (2026-12-19): in `menus` the port is a
few frames behind in two fades (frame 900, the EA logo going to the title:
59.3; frame 1400: 11.1); the loading screen at 1800 differs by 12.0, the
same tip. The menu's `rand()` is seeded from the CPU count at boot, which
differs between the two sides, so `menus` sets `__rand_seed` on both before
the tip is picked. The port reads the cartridge without the N64's timing
and reaches the race sooner: `race` lines the two up with `sync 2000
gRaceSimTime ms` (PORTING.md, step 4). From the race's first update on,
its frames are the race's own time (gRaceSimTime, milliseconds) in 60ths
of a second on both sides: mupen64plus times a frame in video clock cycles
(48.68 MHz) against the CPU counter's 46.875 MHz, so its frames are 3.8%
longer than the console's, and frame for frame the original pulled ahead.

`race` (2026-12-19): 13/13, log clean; the countdown matches (diff 4-5),
the race timers agree to 0.01 s through 18 s, but from frame 2400 the cars
drift apart (bumps at the start go differently, the positions differ by
the end: diff 12-57). Strict mode passes the same. Since 2026-12-22 the race tests hold
`__rand_seed` and the AI's own seed (`gAiRandSeed`) at one value until
the race's GO (the load draws random numbers a different number of times
on the two sides, and the AI seeds from them): `race` matches to frame
3000 (13 s in; 13/13, 4.8/29.3), where a bump with the car ahead goes
differently; `twoplayer` 13/13 (4.7/12.5), `practice` and `airtime`
12/12 (5.0/22.5); `modes` 15/15 (4.0/37.6, was 55.9), but its fade out
of the Hot Wheels Cup screen is a few frames later on the port since
(2700: 17.9).

`save`, `twoplayer`, `modes` (2026-12-21): 16/16 (2.2/12.1), 13/13
(4.7/14.1), 15/15 (4.0/55.9; the cup's race drifts from 3600 as `race`
does), logs clean. `save` found the name keyboard's bug (NOTES.md): the port
showed "B" where the original showed "AB". The pak gets the profile (4800
bytes at 0xd80). `AUDIO=1 ... race`: the same level and tone as the
original; match 0.76-0.80 in the menus, 0.2-0.7 in the race (the cars drift).

Strict mode (2026-12-21) passes `save`, `twoplayer` (15.9 max) and `modes` the same.

`signin`, `practice`, `airtime` (2026-12-22): 12/12 each (3.3/12.1,
4.9/17.6, 5.0/15.9), logs clean; at the end of Practice and Airtime the
cars have drifted as in `race`. After `save` and `signin` each side's pak
has a main and a backup copy of the save, identical and with valid sums. Strict mode
passes the three and `save`.
