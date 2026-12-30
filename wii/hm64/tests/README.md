# Harvest Moon 64: test coverage

Every part of the game, and the script that checks it against the original
(`wii/tools/run-tests.sh hm64 <script>`). See `PORTING.md`, step 4.

| Area | What | Script | Status |
|---|---|---|---|
| Boot | logos, intro, title | `newgame-walk` | covered |
| New game | naming screens (farmer, farm, dog), first morning | `newgame-walk` | covered |
| Farm | walking around the farm and to town | `newgame-wander` | covered |
| How to Play | Mayor's welcome, cow tutorial: barn, silo, feeding | `newgame-barn` | covered up to frame ~9100 (below) |
| How to Play | other tutorials (crops, chickens, tools) | | not yet (black animals seen once on a real Wii) |
| Farm work | tools, planting, watering, harvest, shipping | `farm` | passes, log clean; every frame matches (diff 3) |
| Animals | cows and chickens in the barn and coop: feeding, milking, eggs | `animals` | passes, log clean; every frame matches (diff 1-3); buying, the horse not yet |
| Shops | seeds in the flower shop, a brush at Rick's: the money, the rucksack with both in it | `shop` | passes, log clean, 22 frames, every one matches (diff 3-4); money and tool slots as in the original |
| Town | villagers, dialogue | | partly (`newgame-wander`) |
| Days | sleeping, the next day, weather, seasons | `days` | passes, log clean, 25 frames; only one differs (7878, a night visitor) |
| Events | festivals, cutscenes with the farm visit bank | `festivals-1`, `festivals-2` | pass, logs clean, 56 frames; the dog race ends differently (random) |
| Saves | save in the diary, reload after a restart | | checked by hand on a real Wii |
| Wii options | 60 fps (in-between pictures) on the farm (port only; the screenshots are in-between pictures, but of a still scene) | `fps60-newgame-walk` | runs |
| Wii options | 60 fps while the map moves: in-between pictures as the camera enters the next map tile (port only) | `fps60-map` | right since 2026-12-30: the game measures its map from the camera's tile, so every tile was taken for its neighbour there and the map went half a tile off for one picture |

Script notes:

- These scripts once split from the original at the birthday screen. That
  was a port bug, not the script: the runtime called the game's retrace
  callback twice per game step instead of once, so held directions
  auto-repeated twice as fast. Since the fix, `newgame-walk` and
  `newgame-wander` match the original over their whole length.
- `newgame-barn` matches until the Mayor's welcome speech (frame ~9100). The
  port's text runs one character (one step) behind the original's there, and
  the script presses A every 40 frames, so at one page break an A press turns
  the page in one run and finishes the text in the other. To cover the
  tutorial after it, re-time the A presses in dialogues to land well after
  each page has finished (60+ frames apart), then re-time what follows.

- The scripts that set the game's variables (the day, the money, the animals)
  name them: this game's variables are not at their N64 addresses in the port.

- `shop` is there for a bug every build had until 2026-12-26: a tool or seeds
  bought in a shop cost their money and never arrived. `storeTool` (and
  `checkHaveTool`, `removeTool`) goes past the end of an array on purpose, and
  GCC took that as leave to drop the whole function. The Makefile's
  `-fno-aggressive-loop-optimizations` prevents it.

Known differences from the original, accepted for now:

- The reverb is an approximation of the N64's.
- 240p output can lock up the graphics chip on a real Wii (being investigated);
  480i is fine.
