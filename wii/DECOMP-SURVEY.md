# N64 decompilations: which are complete

Survey of 2026-12-01 (and 2026-12-19, below). Source: every decomp (not recomp or port) in the
Nintendo 64 section of Carter54git/Greates-Games-Decompilations-List, with
each repository's README and live progress badge read. decomp.dev's project
index is shut down (project pages and badges still work). Redo this
regularly: new decomps finish often.

"Code" is the share of code that matches the original, as the project
states it.

## Ported or started here

Harvest Moon 64, Snowboard Kids 1 and 2, Pilotwings 64, Diddy
Kong Racing, Perfect Dark, Banjo-Kazooie, BattleTanx 1 and 2; Goemon's
Great Adventure (from 2026-12-01). Dr. Mario 64 was ported and then removed
(2026-12-05): its decomp's author is not interested in ports.

## Survey of 2026-12-19

Carter54git's list (380 N64 entries, updated 2026-12-19) again, the
nearly-complete projects below, about forty decomps new to the list, and
TheGh0stShip's repositories (they allow ports of all of theirs). Newly
complete, none of them on the Wii's Virtual Console:

| Game | Repository | Code | ROM the decomp builds | Licence, notes |
|---|---|---|---|---|
| Hybrid Heaven | southcitycapture/hybridheaven-decomp | 100% (15,938 of 15,938 functions, "technically complete" 2026-12-12) | USA, SHA-1 16dbc21620b52deab5c5abf8a309ac60adfbee85 | CC0; IDO; naming still going on |
| Hot Wheels Turbo Racing | orymizak/hwtr-decomp | 100% (1,914 of 1,914 functions) | USA (NHWE), SHA-1 94913a07e49005ffd43dfdfa16ff5862bdb93748 | MIT; KMC GCC 2.7.2 |
| Madden 64 | TheGh0stShip/Madden-64 | the ROM byte-exact, but 90.9% as C (3,103 of 3,205 ordinary functions) | USA Rev 0, SHA-1 b0de34b759f18ad86d39a4c68c9840d35ce25809 | TheGh0stShip's; the rest is assembly, so not yet portable |

Not there yet: Superman 64 (TheGh0stShip, 50% of functions), Sydney 2000
(a prototype; the resident program only), Mario Party 3 (92.8%),
Conker's Bad Fur Day (91.3%), Kirby 64 (97% matched), F-Zero X (badges
only). Virtual Pool 64 and Batman Beyond (TheGh0stShip) are empty
repositories so far. No other decomp on the list states 95% or more.

## Next: games the Wii never had

The owner's priority (2026-12-05): games that were not on the Wii's Virtual
Console come first, since a VC release already gives Wii owners those.
Of the finished decomps below, these were on the Wii VC: 1080° Snowboarding,
Mario Golf, Star Fox 64, Mario Kart 64, Paper Mario, Ocarina of Time,
Majora's Mask, Super Mario 64 (and, nearly complete, F-Zero X and Kirby 64).
Not on the Wii VC, in order of preference:

1. **Turok 2: Seeds of Evil** (intake done, wii/turok2/NOTES.md; waiting for the ROM): CC0, all C code matched, its own PC port.
   ROM: US 1.0, SHA-1 fb0400f21e3f043939ab56500c7b12a3231006f1. Its matching
   build needs SN64's GCC (Windows/i386 binaries), so setup.sh would check the
   ROM's checksum only.
2. **Tony Hawk's Pro Skater** (ported 2026-12-05, wii/thps/NOTES.md: boots
   through the attract demo in Dolphin, matching the original): CC0, 2,511 of 2,512 functions in C (62 of them non-matching but
   equivalent; the last is libgcc's `__udivdi3`), its own PC port. ROM: US
   V1.1, SHA-1 4900b6c92fb8df1765e91e891dccc525bb102fe1.
3. **Nagano Winter Olympics '98**, **Rugrats: Scavenger Hunt**
   (TheGh0stShip, as BattleTanx). Intake done 2026-12-05: every C file
   compiles for the Wii, and both use F3DEX 1.x and libultra's audio. Neither
   repository has a licence (BattleTanx's are GPL-3.0): ask the author first.
   ROMs: Nagano USA SHA-1 eaf543e195731031a84f4136b506449209e3a8f5, Rugrats
   USA SHA-1 fb2a62f1625630d6f0beb5fd00a32e12155d50e8. Nagano is blocked
   (2026-12-07): its "100%" covers the main program only, and 13 code
   overlays (395 KB of MIPS, as much as the program) are not decompiled
   (Nagano's porting notes). Rugrats loads no code.
4. **Destruction Derby 64** (ROM supplied 2026-12-07, SHA-1 a2c0799e... =
   the decomp's): no licence, issues off, no contact on the author's profile;
   the README asks people not to port it to PC (the author plans a release).
   The README also calls it an
   AI-generated experiment its author has not reviewed.
5. **Hybrid Heaven** once complete (97.9%).

## Complete (100% matching), not started

| Game | Repository | Code | Notes |
|---|---|---|---|
| 1080° Snowboarding | bigyoshi51/1080-decomp, djsaunde/1080-decomp | 100% | "Complete: 100 % matched." |
| Mario Golf | monde-lointain/mariogolf64 | 100% | 2,040 of 2,040 functions |
| Turok 2: Seeds of Evil | mgrz18/turok2-decomp | 100% | readable C 99.9% |
| Nagano Winter Olympics '98 | TheGh0stShip/Nagano-Winter-Olympics-98-N64 | 100% of the main program | 13 code overlays not decompiled |
| Rugrats: Scavenger Hunt | TheGh0stShip/Rugrats-Scavenger-Hunt | 100% | |
| Destruction Derby 64 | murkantor/Destruction-Decomp-64 | 100% | builds and matches; 38 hand-written asm functions |
| Shiren 2 (Japan only) | mschienbein/shiren2-decomp | 100% | of a "provisional" catalogue |
| Star Fox 64 | sonicdcer/sf64 | 100% | 2,951 functions; PC port exists (Starship) |
| Mario Kart 64 | n64decomp/mk64 | 100% | PC port exists (SpaghettiKart) |
| Paper Mario | pmret/papermario | 100% (US) | |
| Ocarina of Time | zeldaret/oot | 100% | large; PC port exists |
| Majora's Mask | zeldaret/mm | 100% | large; PC port exists |
| Super Mario 64 | n64decomp/sm64 | 100% | Wii ports of it already exist |
| Doom 64 | Erick194/DOOM64-RE | complete | reverse engineering, not matching |

## Nearly complete

| Game | Repository | Code |
|---|---|---|
| Tony Hawk's Pro Skater | andrewnakas/thps64 | 99.8% (2,511 of 2,512 functions) |
| Hybrid Heaven | southcitycapture/hybridheaven-decomp | 97.9% (functions 99.5%) |
| F-Zero X | inspectredc/fzerox | 97.7% |
| Kirby 64 | kirby64ret/kirby64 | 97% matched |
| Hot Wheels Turbo Racing | orymizak/hwtr-decomp | 93.8% |
| Mario Party 3 | ChanceTimeGame/marioparty3 | 92.8% of functions |
| Conker's Bad Fur Day | gipson-dev/64CBFD | 91.3% of functions |

Below that: Puzzle League 58%, Banjo-Tooie 25%, Animal Forest 19%,
Jet Force Gemini 14%, Yoshi's Story 13%. Not read (badge gave nothing):
Pokémon Snap/Stadium, Mario Party 1/2, Donkey Kong 64
(GitLab), Space Station Silicon Valley.

Checked again 2026-12-01 (night): Pokémon Snap (ethteck/pokemonsnap) still
"WIP", no figure; Space Station Silicon Valley (mkst/sssv) about 11%; no
Mario Party decomp near done (Mario Party 2 has a recompilation, not a
decomp). No other N64 decomp finished since the survey.

Checked again 2026-12-22: F-Zero X (no push since 2026-09-17), Kirby 64
(about 57% by its README), Mario Party 3 (92.8% of functions, unchanged)
and Conker's Bad Fur Day (92.25% of functions, pushed today) are not
finished; a web search found no other N64 decomp completed since the
19th.
