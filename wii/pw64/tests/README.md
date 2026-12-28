# Pilotwings 64: test coverage

Every mode of the game, and the script that checks it against the original
(`wii/tools/run-tests.sh pw64 <script>`). A mode is covered when a script
reaches it and its screenshots match. See `PORTING.md`, step 4.

The test clock is `gGfxFrameCount`, the frames the game has drawn. Every run
starts without save data. Tests of what a new save keeps locked (classes A,
B and Pilot, the bonus games, Birdman) poke a save file with every test
played at full points into the game's memory on the title screen
(`make-save.py` prints the lines), and pick file 1. The game's states (`game.conf` `state=` lines:
screen, map, pilot, vehicle, class) are logged, and the report lists the
ones no script reaches.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | intro flight, title logo, title screen | `attract` | covered |
| Boot | the title left alone: the demo flight | `demo` | covered (later than the original, see below) |
| Menus | file menu (new file 1), vehicle and class select, pilot select, class overview, test details | `hangglider-beginner` | covered |
| Hang glider | Beginner test 1, the flight, landing, the results | `hangglider-beginner` | covered |
| Rocket belt | Beginner test 1 and its flight, pilot Kiwi | `rocketbelt-beginner` | covered |
| Rocket belt in the air | both thrusters, a turn, the small thruster, the fall; the clock and the fuel gauge run (the clock starts at the first A of the flight, so it stands at 0 in the two tests that stay on the ground; the original still has the menu's A there) | `rocketbelt-fly` | covered |
| Gyrocopter | Beginner test 1 and its flight, pilot Goose | `gyrocopter-beginner` | covered |
| Options | the options screen and back | `options` | covered (what each option does, not yet) |
| Class A | hang glider test 1 and its flight, pilot Hawk | `class-a-hangglider` | covered (flight later than the original) |
| Class B | rocket belt test 1 and its flight, pilot Ibis | `class-b-rocketbelt` | covered |
| Pilot class | gyrocopter test 1 and its flight, pilot Robin | `pilot-gyrocopter` | covered |
| Bonus games | Cannonball, Sky Diving, Jumble Hopper level 1: menus and the start | `cannonball`, `skydiving`, `jumble-hopper` | covered |
| Birdman | Crescent Island: menus and flight | `birdman` | covered |
| High flight | rocket belt to 660 m, looking out to sea; full-size screenshots | `sea-high` | covered (the far plane: where the sea ends) |
| Endings | results of a Cannonball, congratulations, credits | | not yet: need a scored flight that earns a new medal |

Inputs: the menus read the analog stick, not the d-pad, and a push must be
held for about 30 frames (8 is too short). Vehicle select with that save:
three pushes right open the extra games (Birdman's islands on top, then
Cannonball, Sky Diving, Jumble Hopper). Pilot select is two across, three
down: Lark Kiwi / Goose Ibis / Hawk Robin.

Known differences from the original, accepted:

- The game moves everything by its clock (seconds measured with the CPU
  counter), not per frame, and the port draws more frames per second than
  the original. Menus wait for input and match frame for frame; anything
  timed (the intro, the wait before the demo, a flight) is a little behind
  the original at the same frame number. Flights are checked for running
  cleanly and reaching the right states, not frame by frame.
