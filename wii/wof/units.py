#!/usr/bin/env python3
"""The decomp's C units the Wheel of Fortune build compiles.

The decomp has one file per function (src/main/func_<vram>.c), listed in
MATCHED.tsv with its class (game, sdk, rsp, handwritten) and outcome (exact:
the game's own C; donor: library C taken from another decomp). A donor file
holds the whole library source it came from, so a source with several
functions appears once per function, each copy the same.

  game  every game unit (class game, outcome exact) except the libgcc
        helper __umoddi3 (the Wii's libgcc has its own)
  lib   one copy of each library source in KEEP: the sequence and sound
        players, the gu maths and the SDK scheduler. The rest of libultra
        (the OS, the synthesizer, the drivers) is the runtime's.

Usage: units.py <decomp> game|lib
"""
import csv
import os
import sys

decomp, which = sys.argv[1:3]

# Donor sources built from the decomp, by the path the donor had (MATCHED.tsv
# 'how': "donor unit <project>: <path>").
KEEP = {
    # The classic audio library's players (BattleTanx keeps the same set).
    "src/libultra/al_bank_file.c", "src/libultra/al_cents2ratio.c", "src/libultra/al_copy.c",
    "src/libultra/al_csp_play.c", "src/libultra/al_csp_set_bank.c", "src/libultra/al_csp_set_seq.c",
    "src/libultra/al_csp_stop.c", "src/libultra/al_event.c", "src/libultra/al_seq.c",
    "src/libultra/al_seqplayer.c", "src/libultra/al_sndp_allocate.c", "src/libultra/al_sndp_deallocate.c",
    "src/libultra/al_sndp_get_state.c", "src/libultra/al_sndplayer.c", "src/libultra/al_sndp_play.c",
    "src/libultra/al_sndp_set_fx_mix.c", "src/libultra/al_sndp_set_pitch.c", "src/libultra/al_sndp_set_sound.c",
    "src/libultra/al_sndp_set_vol.c", "src/libultra/al_sndp_stop.c",
    "src/audio/cseq.c", "src/audio/csplayer.c", "src/audio/sndpsetpan.c",
    # The gu maths.
    "src/libultra/gu_cosf.c", "src/libultra/gu_look_at.c", "src/libultra/gu_mtx.c", "src/libultra/gu_mtx_ident.c",
    "src/libultra/gu_mtx_l2f.c", "src/libultra/gu_perspective.c", "src/libultra/gu_sinf.c",
    "src/gu/mtxcatf.c", "src/gu/random.c", "src/gu/rotaterpy.c", "src/gu/scale.c", "src/gu/translate.c",
    # The SDK's scheduler (osSc*: not the OS).
    "src/sched/sched.c",
}
# Units filed as game code that are not the game's.
NOT_GAME = {"src/main/func_80038718.c"}  # __umoddi3 (libgcc2)

out, seen = [], set()
with open(os.path.join(decomp, "MATCHED.tsv")) as f:
    rows = sorted(csv.DictReader(f, delimiter="\t"), key=lambda r: int(r["vram"], 16))
for r in rows:
    if which == "game":
        if r["unit_class"] == "game" and r["outcome"] == "exact" and r["source"] not in NOT_GAME:
            out.append(r["source"])
    elif r["outcome"] == "donor":
        path = r["how"].split(": ", 1)[-1]
        if path in KEEP and path not in seen:
            seen.add(path)
            out.append(r["source"])
if which == "lib" and seen != KEEP:
    sys.exit(f"units.py: not in MATCHED.tsv: {' '.join(sorted(KEEP - seen))}")
print(" ".join(out))
