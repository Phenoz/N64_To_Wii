# Scooby-Doo! Classic Creep Capers tests

| test | covers |
|---|---|
| attract | boot with a new Controller Pak and its save note, the publishers' cards, the title, the five recorded demos |
| newgame | START through the cards and the title, a new game: the episode's card, the opening talk, walking down the road |
| tour-1 to tour-4 | every room of the four episodes (56): entered by its name, a dialogue closed, a short walk |
| save | the pause menu: the game saved to the Controller Pak, the slot shown, back to the title |
| load | the save `save` made, looked up in the options, loaded and played on (`pak from save`: run it after `save`) |
| options | the options with nothing saved, volumes, controller |
| credits | the credits, 1,200 pictures of them |
| inventory | the inventory with eight things in it (given by a poke) |
| catch | the second episode's kitchen game, to the end of the round |
| chase-ski | the second episode's ski chase, steered between the trees |
| chase-jungle | the third episode's chase, until Shaggy's courage is gone and the episode starts over |

How they line up: a frame is a picture handed over (`gFrameBufferIndex`,
`tick_addr` in `game.conf`). `sync 1000 gTitleMusicHandle` starts both sides
together at the title. The chases and the kitchen game line up on the room's
own steps instead (`sync 1500 gRoomTick ... ge 30`): the original starts a room
by catching up on the retraces that passed while it loaded, five steps ahead of
the port in the ski chase.

Random numbers: `poke 1 80068d20 ac2000b0` changes one instruction of the
original's `set_random_seed`, which then stores 0 instead of the clock; the
port's test build takes the same poke as the sign to do so too
(`scooby_test_poked`). `stallclock 60 0 300` counts retraces while the game
waits at its question about the save note, which the next `press` answers.

Differences that are fine (median per test 1.4 to 4.8, 2026-12-28): fades and
camera cuts one picture apart (attract 700, tour-1 1990), and the fast camera of
the ski chase (1590 to 1680, up to 16).

Sound (`AUDIO=1`): a full-size screenshot holds the port up long enough to make
gaps in its sound, so these tests score low. A copy of `attract` with only its
last `shot` matches at 0.8 to 0.98 with the original's loudness.

On the Wii (2026-12-29): all 14 pass, every screenshot there, logs clean, the
scores within 2.4 of Dolphin's, the save loaded back, 30 pictures a second. The
same frames differ, by the same one step.
