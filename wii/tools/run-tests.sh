#!/usr/bin/env bash
# Run a game's test scripts on the port (headless Dolphin) and on the original
# ROM (headless Mupen64Plus), compare the screenshots and check the port's log.
#
#   wii/tools/run-tests.sh <game> [test ...]      e.g. run-tests.sh sk2 race-2p
#
# Tests are wii/<game>/tests/<name>.txt (format: see the top of
# wii/n64rt/plat_wii.c). Header lines the runner reads:
#   # covers: <what the test exercises>      shown in the report
#   # port-only                              no reference run or comparison
#
# Results go to wii/out/<game>/ (never committed: the screenshots are the game's
# graphics): per test the port's and the original's screenshots, a side by side
# sheet (compare.png), the port's log and the log check; report.md sums up.
# A reference run is reused while its script is unchanged.
#
# A test PASSES when the port produced every screenshot and its log is clean
# (wii/tools/logcheck.py). The difference scores are for review: timing drift
# between the two runs makes some difference normal, so look at the sheets of
# the high ones. Needs the game's ROM at wii/dolphin-user/Load/WiiSDSync/n64wii/<game>/<game>.z64.
#
# N64RT_STRICT=1: run the port in Dolphin's strict mode (run-headless.sh:
# MMU, data cache, one CPU thread), closer to a real Wii and several times
# slower; results go to wii/out/<game>-strict/ so they sit beside the normal
# ones. STRICT_SLOWDOWN (default 4) scales the time allowed.
#
# N64RT_FF=1: the port fast-forwards to shortly before each test's first
# screenshot (script line "fastforward", wii/n64rt/plat_wii.c: nothing
# drawn, the game's waiting skipped): FF_MARGIN (default 60) frames before
# the first screenshot or the last input before it (tools/ff_frame.awk);
# FF_DRAW=1 (or "fastforward=draw" in game.conf) draws the frames
# meanwhile. Not for a game whose game.conf has "fastforward=no". Results go
# to wii/out/<game>-ff/.
#
# N64RT_GPU=sw: draw with Dolphin's software renderer, which reproduces the
# Wii GPU's clipping and rasterizer (run-headless.sh); Vulkan on the PC's GPU
# smooths the picture and drew over cracks the Wii shows. About 20 times
# slower: a pass over key tests, in the background. Results go to
# wii/out/<game>-sw/ (<game>-strict-sw/ with N64RT_STRICT=1). GPU_SLOWDOWN
# (default 25) scales the time allowed.
#
# N64RT_FPS60=1: the port with the 60 fps setting (in-between pictures); no
# original. Each screenshot is four pictures (settings line fps=60-check,
# wii/n64rt/gfx_gx.c), judged by tools/fps60check.py: inbetween.txt and
# inbetween.png per test. Results go to wii/out/<game>-fps60/.
#
# AUDIO=1: keep the port's sound (Dolphin's dump, port/port-audio.wav) and
# compare it with the original's (ref/ref-audio.wav, recorded whenever the
# reference runs; an older reference run may have lost it: delete
# ref/script.txt to run it again): audio.txt, window by window, and
# audio.png, the two spectrograms (wii/tools/audiocompare.py).
#
# N64RT_HW_LOG=<folder>: no Dolphin; the port's side is the log a real Wii
# wrote (wii/tools/hw-test.sh), <folder>/<test>.log. Results go to
# wii/out/<game>-wii/.
#
# N64RT_ELF=<program.elf>: run that build of the port instead of building one;
# results in wii/out/<game>-<its name without "<game>-">/ (number_check.sh).
# N64RT_LANE=<n> (2, 3...): in a Dolphin profile of its own (wii/out/lane<n>/,
# made here with the games it runs), so that tests of different games can run
# at the same time; each lane under its own lock. Two lanes at most on four
# cores, and not for the same game (they would share its report.md).
set -uo pipefail

here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
wii="$(cd -- "$here/.." && pwd)"
root="$(cd -- "$wii/.." && pwd)"
game="${1:?usage: run-tests.sh <game> [test ...]}"
shift
gdir="$wii/$game"
[ -f "$gdir/game.conf" ] || { echo "no $gdir/game.conf"; exit 2; }
conf() { sed -n "s/^$1=//p" "$gdir/game.conf" | head -1; }
py="$root/.venv/bin/python"
user="$wii/dolphin-user"
shots="$wii/shots"
if [ -n "${N64RT_LANE:-}" ] && [ -z "${N64RT_HW_LOG:-}" ]; then
    main="$user"
    user="$wii/out/lane$N64RT_LANE/dolphin"
    shots="$wii/out/lane$N64RT_LANE/shots"
    if [ ! -f "$user/Load/WiiSDSync/n64wii/$game/$game.z64" ]; then
        mkdir -p "$user/Load/WiiSDSync/n64wii/$game" "$shots"
        [ -d "$user/Config" ] || cp -r "$main/Config" "$main/GC" "$main/Wii" "$user/"
        cp "$main/Load/WiiSDSync/n64wii/$game/$game.z64" "$user/Load/WiiSDSync/n64wii/$game/" 2>/dev/null
    fi
fi
rom="$user/Load/WiiSDSync/n64wii/$game/$game.z64"
[ -f "$rom" ] || { echo "put your ROM at $rom (the test SD card) first"; exit 2; }

# The test SD card is the runner's own. Full-width picture, so the screenshots
# line up with the original's whatever TV shape Dolphin reports.
printf 'aspect=stretch\n' >"$user/Load/WiiSDSync/n64wii/$game/settings.txt"

# N64RT_240P=1: with the 240p setting (results in wii/out/<game>-240p/).
[ "${N64RT_240P:-0}" = 1 ] && printf 'video=240p\n' >>"$user/Load/WiiSDSync/n64wii/$game/settings.txt"
# N64RT_FPS60=1: with in-between pictures (wii/out/<game>-fps60/).
[ "${N64RT_FPS60:-0}" = 1 ] && printf 'fps=60-check\n' >>"$user/Load/WiiSDSync/n64wii/$game/settings.txt"

# shellcheck disable=SC1091
source "$root/toolchain/env.sh"
elf="$gdir/$(conf test_elf)"
# A Wii run's log is compared with the program it ran: no rebuild.
if [ -n "${N64RT_ELF:-}" ]; then
    elf="$N64RT_ELF"
elif [ -z "${N64RT_HW_LOG:-}" ] || [ ! -f "$elf" ]; then
    echo "== building the test program"
    make -C "$gdir" SHOTS=1 -j"$(nproc)" >"$wii/out-build-$game.log" 2>&1 || { tail -20 "$wii/out-build-$game.log"; exit 2; }
    rm -f "$wii/out-build-$game.log"
fi

if [ $# -gt 0 ]; then
    tests=("$@")
else
    tests=()
    for f in "$gdir"/tests/*.txt; do tests+=("$(basename "$f" .txt)"); done
fi

out="$wii/out/$game"
[ "${N64RT_STRICT:-0}" = 1 ] && out="$wii/out/$game-strict"
[ "${N64RT_GPU:-}" = sw ] && out="$out-sw"
[ "${N64RT_FF:-0}" = 1 ] && out="$out-ff"
[ "${N64RT_240P:-0}" = 1 ] && out="$out-240p"
[ "${N64RT_FPS60:-0}" = 1 ] && out="$out-fps60"
[ -n "${N64RT_HW_LOG:-}" ] && out="$wii/out/$game-wii"
[ -n "${N64RT_ELF:-}" ] && out="$out-$(basename "$N64RT_ELF" .elf | sed "s/^$game-//")"
# REF_GFX=angrylion: the original drawn by angrylion-rdp-plus, as the N64's
# RDP draws (run-reference.sh); results in wii/out/<game>-angrylion/. A game
# whose game.conf says ref_gfx=angrylion always uses it (in wii/out/<game>/).
[ -n "${REF_GFX:-}" ] && [ "$REF_GFX" != glide64mk2 ] && out="$out-$REF_GFX"
mkdir -p "$out"
report="$out/report.md"
{
    echo "# $(conf title): test report"
    echo
    echo "$(date '+%Y-%m-%d %H:%M'), $(git -C "$root" rev-parse --short HEAD)$(git -C "$root" diff --quiet || echo ' + uncommitted changes')"
    echo
    echo "| test | covers | result | screenshots | log | diff median / max | first divergence |"
    echo "|---|---|---|---|---|---|---|"
} >"$report"

# The game's state variables (game.conf "state=" lines): the port's test
# build logs their changes, for the state coverage at the end of the report.
watch_lines=""
if grep -q '^state=' "$gdir/game.conf"; then
    n64elf="$root/$(conf decomp)/$(conf n64_elf)"
    while read -r sym size _; do
        # <symbol> or <symbol>+<offset>, for a field of a struct
        base="${sym%%+*}"; off=0; [ "$base" != "$sym" ] && off="${sym#*+}"
        addr="$([ -f "$n64elf" ] && mips-linux-gnu-readelf -s -W "$n64elf" | awk -v s="$base" '$8==s{print $2; exit}')"
        [ -n "$addr" ] && addr="$(printf '%08x' $((0x$addr + off)))"
        [ -n "$addr" ] && watch_lines+="watch $addr $size $sym"$'\n'
    done < <(sed -n 's/^state=//p' "$gdir/game.conf")
fi

# "poke"/"pokeb"/"pokep"/"peek"/"pokeif" (and "clockstep", "sync") lines may name a variable instead of a hex address:
# <symbol>[+<offset>]. Each side gets its own address: the port's from its
# ELF, the original's from the N64 ELF, or for a static variable (no N64
# symbol) from a game.conf line "addr=<symbol> <hex address>".
# The value of a "poke" may be an address too: &<symbol>.
symtab_port="$out/symbols-port.txt"
symtab_ref="$out/symbols-ref.txt"
powerpc-eabi-nm "$elf" | awk 'NF==3{print $3, $1}' >"$symtab_port"
{
    n64elf_syms="$root/$(conf decomp)/$(conf n64_elf)"
    [ -f "$n64elf_syms" ] && mips-linux-gnu-readelf -s -W "$n64elf_syms" | awk 'NF==8 && $1!="Num:" && $7!="UND"{print $8, $2}'
    # A game without an N64 build (Turok 2): game.conf "n64_layout=<json>",
    # the decomp's link layout, [name, address, size, ...] per symbol.
    n64layout="$(conf n64_layout)"
    [ -z "$n64layout" ] || "$py" -c 'import json, sys
for s in json.load(open(sys.argv[1]))["symbols"]:
    if s[0] and s[1]: print(s[0], "%08x" % s[1])' "$root/$(conf decomp)/$n64layout"
    sed -n 's/^addr=//p' "$gdir/game.conf"
} >"$symtab_ref"
resolve_pokes() { # <script> <symbol table>
    "$py" - "$1" "$2" <<'PY'
import re, sys
addr = {}
for line in open(sys.argv[2]):
    p = line.split()
    if len(p) == 2:
        addr.setdefault(p[0], int(p[1], 16))
for line in open(sys.argv[1]):
    p = line.split()
    if len(p) >= 4 and p[0] in ("poke", "pokeb", "pokep", "peek") and not re.fullmatch(r"[0-9a-fA-F]+", p[2]):
        sym, _, off = p[2].partition("+")
        if sym not in addr:
            sys.exit(f"run-tests: no address for {sym} ({line.strip()})")
        p[2] = "%08x" % (addr[sym] + (int(off, 0) if off else 0))
        line = " ".join(p) + "\n"
    if len(p) >= 4 and p[0] in ("poke", "pokep") and p[-1].startswith("&"):
        # the value is an address: a function to call, a structure
        if p[-1][1:] not in addr:
            sys.exit(f"run-tests: no address for {p[-1][1:]} ({line.strip()})")
        p[-1] = "%08x" % addr[p[-1][1:]]
        line = " ".join(p) + "\n"
    elif len(p) == 7 and p[0] == "pokeif":
        for k in (2, 5):
            if not re.fullmatch(r"[0-9a-fA-F]+", p[k]):
                sym, _, off = p[k].partition("+")
                if sym not in addr:
                    sys.exit(f"run-tests: no address for {sym} ({line.strip()})")
                p[k] = "%08x" % (addr[sym] + (int(off, 0) if off else 0))
        line = " ".join(p) + "\n"
    elif len(p) == 2 and p[0] == "clockstep" and not re.fullmatch(r"[0-9a-fA-F]+", p[1]):
        sym, _, off = p[1].partition("+")
        if sym not in addr:
            sys.exit(f"run-tests: no address for {sym} ({line.strip()})")
        line = "clockstep %08x\n" % (addr[sym] + (int(off, 0) if off else 0))
    elif len(p) >= 3 and p[0] == "sync" and not re.fullmatch(r"[0-9a-fA-F]+", p[2]):
        sym, _, off = p[2].partition("+")
        if sym not in addr:
            sys.exit(f"run-tests: no address for {sym} ({line.strip()})")
        line = " ".join(["sync", p[1], "%08x" % (addr[sym] + (int(off, 0) if off else 0))] + p[3:]) + "\n"
    sys.stdout.write(line)
PY
}

failed=0
for t in "${tests[@]}"; do
    script="$("$here/test_script.sh" "$game" "$t")" || { failed=1; continue; }
    covers="$(sed -n 's/^# *covers: *//p' "$script" | head -1)"
    portonly=0; grep -q '^# *port-only' "$script" && portonly=1
    [ "${N64RT_FPS60:-0}" = 1 ] && portonly=1
    last="$(awk '$1=="shot"{print $2}' "$script" | sort -n | tail -1)"
    want="$(awk '$1=="shot"{print $2}' "$script" | sort -un | wc -l)"
    t_out="$out/$t"
    mkdir -p "$t_out/port" "$t_out/ref"
    echo "== $t: $covers"

    # The original, in the background while Dolphin runs.
    # It is run again when the script or the reference settings change.
    refpid=""
    refset="${REF_SET:-$(conf ref_set)}"
    refromset="${REF_ROM_SET:-$(conf ref_rom_set)}"
    refgfx="${REF_GFX:-$(conf ref_gfx)}"; refgfx="${refgfx:-glide64mk2}"
    # "pak from <test>": start with the pak that test ended with, on both
    # sides (its port/ and ref/ pak.mpk; run it first).
    pakfrom="$(awk '$1=="pak" && $2=="from"{print $3}' "$script")"
    if [ -n "$pakfrom" ]; then
        src="$out/$pakfrom"
        if [ ! -f "$src/port/pak.mpk" ] || { [ $portonly = 0 ] && [ ! -f "$src/ref/pak.mpk" ]; }; then
            echo "   FAIL: no pak from $pakfrom: run that test first"; failed=1; continue
        fi
    fi
    # A name or number the script has wrong: said now, not after a long run on
    # the first half of it.
    if [ -z "${N64RT_HW_LOG:-}" ] && ! why="$(resolve_pokes "$script" "$symtab_port" 2>&1 >/dev/null)"; then
        echo "   FAIL: the script cannot be read: $(printf '%s' "$why" | tail -1)"; failed=1; continue
    fi
    refkey="$(cat "$script"; echo "# ref_set: $refset"; [ -z "$refromset" ] || echo "# ref_rom_set: $refromset"
              [ "$refgfx" = glide64mk2 ] || echo "# ref_gfx: $refgfx"
              [ -z "$(conf ref_shot_late)" ] || echo "# ref_shot_late: $(conf ref_shot_late)"
              [ -z "$pakfrom" ] || echo "# pak: $(md5sum <"$src/ref/pak.mpk" 2>/dev/null | cut -c1-32)")"
    # (and when a test with a pak has no stored pak: one cached from before
    # the runner stored them)
    # The same run made for another results directory (wii/out/<game>/ for a
    # Wii batch or a strict pass): copied, script.txt (written last) last.
    other="$wii/out/$game/$t/ref"
    if [ $portonly = 0 ] && [ "$other" != "$t_out/ref" ] &&
        [ "$refkey" != "$(cat "$t_out/ref/script.txt" 2>/dev/null)" ] &&
        [ "$refkey" = "$(cat "$other/script.txt" 2>/dev/null)" ]; then
        rm -rf "$t_out/ref"
        mkdir -p "$t_out/ref"
        cp -p "$other"/* "$t_out/ref/" && rm -f "$t_out/ref/script.txt" && cp -p "$other/script.txt" "$t_out/ref/"
    fi
    if [ $portonly = 0 ] && { [ "$refkey" != "$(cat "$t_out/ref/script.txt" 2>/dev/null)" ] ||
                               { grep -q '^pak' "$script" && [ ! -f "$t_out/ref/pak.mpk" ]; }; }; then
        rm -f "$t_out"/ref/ref-*.png "$t_out/ref/script.txt"
        # (a name it cannot resolve: no run of the original, said here and
        # in its run.txt, rather than half a script)
        if ! resolve_pokes "$script" "$symtab_ref" >"$t_out/ref/resolved.txt" 2>"$t_out/ref/run.txt"; then
            echo "   no run of the original: $(cat "$t_out/ref/run.txt")"
        else
            ( N64RT_ROM="$rom" N64RT_RAND_ADDR="$(conf tick_addr)" N64RT_SHOT_LATE="$(conf ref_shot_late)" \
                REF_PAK="${pakfrom:+$src/ref/pak.mpk}" REF_PAK_NAME="$([ -z "$pakfrom" ] || cat "$src/ref/pak.name")" REF_SET="$refset" REF_ROM_SET="$refromset" REF_GFX="$refgfx" \
                "$wii/reference/run-reference.sh" "$t_out/ref/resolved.txt" "$t_out/ref" >"$t_out/ref/run.txt" 2>&1 &&
                printf '%s\n' "$refkey" >"$t_out/ref/script.txt" ) &
            refpid=$!
        fi
    fi

    # The port.
    # (Not for a Wii run's log: that leaves Dolphin's script and shots alone,
    # as a Dolphin run may be using them.)
    sdgame="$user/Load/WiiSDSync/n64wii/$game"
    [ -n "$pakfrom" ] && [ -z "${N64RT_HW_LOG:-}" ] && cp "$src/port/pak.mpk" "$sdgame/$(cat "$src/port/pak.name")"
    [ -n "${N64RT_HW_LOG:-}" ] || { resolve_pokes "$script" "$symtab_port" | sed 's/^pak from .*/pak keep/'; printf '%s' "$watch_lines"
      if [ "${N64RT_FF:-0}" = 1 ] && [ "$(conf fastforward)" != no ]; then
          f="$(awk -v m="${FF_MARGIN:-60}" -f "$here/ff_frame.awk" "$script")"
          [ -n "$f" ] && echo "fastforward $f$({ [ "${FF_DRAW:-0}" = 1 ] || [ "$(conf fastforward)" = draw ]; } && echo " draw")"
      fi; } >"$user/Load/WiiSDSync/n64wii/$game/test.txt"
    [ -n "${N64RT_HW_LOG:-}" ] || rm -f "$shots"/frame-*.png
    rm -f "$t_out"/port/frame-*.png
    secs="$(awk -v b="$(conf boot_secs)" -v f="$(conf secs_per_frame)" -v n="$last" -v k="$(( $([ "${N64RT_STRICT:-0}" = 1 ] && echo "${STRICT_SLOWDOWN:-4}" || echo 1) * $([ "${N64RT_GPU:-}" = sw ] && echo "${GPU_SLOWDOWN:-25}" || echo 1) ))" 'BEGIN{printf "%d", k * (b + 1.5 * f * n)}')"
    if [ -n "${N64RT_HW_LOG:-}" ]; then
        # The run a real Wii made (its log holds the screenshots as text).
        if [ -f "$N64RT_HW_LOG/$t.log" ]; then
            cp "$N64RT_HW_LOG/$t.log" "$t_out/port/run.log"
            "$root/.venv/bin/python" "$wii/tools/log2png.py" "$t_out/port/run.log" "$t_out/port" >/dev/null 2>&1
        else
            echo "   no Wii log for $t ($N64RT_HW_LOG/$t.log)"
            : >"$t_out/port/run.log"
        fi
    else
        # Again (twice at most) when the PC's own graphics chip hung: all
        # pictures after that are black, whatever the port draws.
        for again in 1 2 3; do
            N64RT_STOP_AFTER_SHOT="$last" "$wii/run-headless.sh" "$elf" "$secs" >/dev/null 2>&1
            grep -aqm1 VK_ERROR_DEVICE_LOST "$user/run.log" || break
            [ $again = 3 ] && break
            echo "   the PC's graphics chip hung (VK_ERROR_DEVICE_LOST): running $t again"
            rm -f "$shots"/frame-*.png
            [ -z "$pakfrom" ] || cp "$src/port/pak.mpk" "$sdgame/$(cat "$src/port/pak.name")"
        done
        mv "$shots"/frame-*.png "$t_out/port/" 2>/dev/null
        cp "$user/run.log" "$t_out/port/run.log"
        [ -z "$pakfrom" ] || rm -f "$sdgame/$(cat "$src/port/pak.name")"
        if [ "${AUDIO:-0}" = 1 ]; then
            dump="$(ls -t "$user"/Dump/Audio/*dspdump.wav 2>/dev/null | head -1)"
            [ -n "$dump" ] && cp "$dump" "$t_out/port/port-audio.wav"
        fi
    fi
    # The pak the port ended with (port/pak.mpk, its file name in pak.name),
    # rebuilt from the log's PAKDUMP lines (plat_pak_dump), for a test that
    # starts from it. A Wii run's log has them too.
    rm -f "$t_out/port/pak.mpk" "$t_out/port/pak.name"
    if grep -q '^pak' "$script"; then
        "$py" - "$t_out/port/run.log" "$t_out/port" "$game" <<'PY'
import re, sys
log, out, game = sys.argv[1:4]
pak, seen, name = bytearray(0x8000), False, game + ".mpk"
for line in open(log, errors="replace"):
    m = re.search(r"PAKDUMP ([0-9a-f]{4}) ([0-9a-f]{128})\s*$", line)
    if m:
        at = int(m.group(1), 16)
        pak[at:at + 64] = bytes.fromhex(m.group(2))
        seen = True
    m = re.search(r"save file \S*/([^/\s]+\.mpk):", line)
    if m:
        name = m.group(1)
if seen:
    open(out + "/pak.mpk", "wb").write(pak)
    open(out + "/pak.name", "w").write(name + "\n")
PY
    fi
    got="$(ls "$t_out"/port/frame-*.png 2>/dev/null | wc -l)"
    if "$py" "$here/logcheck.py" "$t_out/port/run.log" "$elf" >"$t_out/logcheck.txt"; then log=clean; else log="$(grep -c '^PROBLEM' "$t_out/logcheck.txt") problem(s)"; fi

    [ -n "$refpid" ] && wait "$refpid"
    if [ "${AUDIO:-0}" = 1 ]; then
        if [ -f "$t_out/ref/ref-audio.wav" ] && [ -f "$t_out/port/port-audio.wav" ]; then
            "$py" "$here/audiocompare.py" "$t_out/ref/ref-audio.wav" "$t_out/port/port-audio.wav" "$t_out/audio.png" >"$t_out/audio.txt" 2>&1
            echo "   sound: $(grep -c '<-' "$t_out/audio.txt") window(s) marked ($t_out/audio.txt)"
        else
            echo "   sound: no ref/ref-audio.wav or port dump to compare"
        fi
    fi
    diffs="-"; split="-"
    if [ "${N64RT_FPS60:-0}" = 1 ]; then
        "$py" "$here/fps60check.py" "$t_out/port" "$t_out/inbetween.png" "$script" >"$t_out/inbetween.txt" 2>&1
        diffs="$(tail -1 "$t_out/inbetween.txt")"
    fi
    if [ $portonly = 0 ]; then
        if N64RT_REF_CROP="$(conf ref_crop)" "$py" "$wii/reference/compare.py" "$t_out/port" "$t_out/ref" "$t_out/compare.png" 3 >"$t_out/compare.txt" 2>&1; then
            diffs="$(awk '/^frame/{print $4}' "$t_out/compare.txt" | sort -n | awk '{a[NR]=$1} END{if (NR) printf "%.1f / %.1f", a[int((NR+1)/2)], a[NR]}')"
            split="$(sed -n 's/^first divergence: //p' "$t_out/compare.txt" | sed 's/ -> .*//')"
        else
            diffs="no reference frames (see $t_out/ref/run.txt)"
        fi
    fi

    result=PASS
    if [ "$got" -lt "$want" ] || [ "$log" != clean ]; then result=FAIL; failed=1; fi
    # "# same at the end: <address>" in the script: the last value its "peek"
    # lines read there must be the original's.
    same="$(sed -n 's/^# same at the end: *\([0-9a-f]\{8\}\).*/\1/p' "$script" | head -1)"
    if [ -n "$same" ] && [ $portonly = 0 ]; then
        vref="$(sed -n "s/^PEEK [0-9]* $same: \([0-9a-f]*\).*/\1/p" "$t_out/ref/peeks.txt" | tail -1)"
        vport="$(grep -a "PEEK [0-9]* $same: " "$t_out/port/run.log" | tail -1 | sed "s/.*PEEK [0-9]* $same: \([0-9a-f]*\).*/\1/")"
        if [ -z "$vport" ] || [ "$vref" != "$vport" ]; then
            result=FAIL; failed=1
            echo "   value at $same: original ${vref:-none}, port ${vport:-none}"
        fi
    fi
    echo "   $result: $got/$want screenshots, log $log, diff $diffs"
    [ "$split" != "-" ] && echo "   first divergence: $split (see $t_out/first-diff.png)"
    [ "$log" != clean ] && sed 's/^/   /' "$t_out/logcheck.txt" | head -8
    echo "| $t | $covers | $result | $got/$want | $log | $diffs | $split |" >>"$report"
done

if [ -n "$watch_lines" ]; then
    { echo; "$py" "$here/state_coverage.py" "$game"; } >>"$report"
    echo
    tail -1 "$report"
fi
echo
echo "report: $report"
exit $failed
