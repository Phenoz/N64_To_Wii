#!/usr/bin/env python3
"""Writes tests/campaign-<mission>.txt: the campaign started at each mission
(but the first, which `battle` covers) by setting the mission a password would
(gMissionSelectionState at 0x80125548: list entry, Tank Bucks), then the
`battle` presses. Run from the repository root; names: list entries."""
import sys
# list index -> (slug, name)
M = {5:("sf-breakout","SF Breakout"),7:("truck-stop","Truck Stop"),9:("texas","Texas Slave Fortress"),10:("drive-in","Drive In"),
     12:("dc-mall","DC Mall"),14:("white-house","White House"),16:("parliament","Houses of Parliament"),17:("tower-bridge","Tower Bridge"),
     18:("tower-of-london","Tower of London"),19:("bistro","Bistro"),20:("champs-elysee","Champs Elysee"),21:("eiffel-tower","Eiffel Tower"),
     23:("brandenburg-gate","Brandenburg Gate"),24:("berlin-war-zone","Berlin War Zone"),26:("escape-from-berlin","Escape from Berlin"),
     27:("shore-patrol","Shore Patrol"),29:("assault-on-sf","Assault on SF"),31:("alcatraz","Alcatraz")}
want = sys.argv[1:] or [str(i) for i in M]
battle = [l for l in open("wii/bt2/tests/battle.txt").read().splitlines() if l.startswith("press")]
for w in want:
    i = int(w); slug, name = M[i]
    L = [f"# covers: the campaign started at {name} (mission list entry {i}, set as a mission password would: gMissionSelectionState at 0x80125548, with the 30 Tank Bucks a new campaign starts with), then as `battle`: the Controller Pak notice, Game Setup, the briefing, the mission with A held to fire and the stick forward (frames are retraces; port only, as `battle`)",
         "# port-only",
         f"poke 200 80125548 {i:x}", "poke 200 8012554c 1e"] + battle + [
         "stick 3100 600 0 70", "press 3100 600 A",
         "shot 1500", "shot 1900", "shot 2300", "shot 2700", "shot 3100", "shot 3400", "shot 3700"]
    open(f"wii/bt2/tests/campaign-{slug}.txt","w").write("\n".join(L)+"\n")
    print(slug)
