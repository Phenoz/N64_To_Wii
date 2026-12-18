#!/usr/bin/env bash
# Every test of the given games on the Wii (over the network) and in Dolphin,
# then each compared with the original and the two with each other.
#
#   wii/tools/wii-sweep.sh [game ...]     (default: every game with tests on the
#                                          current runtime, except work in progress)
#
# The Wii waits on the Homebrew Channel's main screen (hw-test.sh net). The
# two sides run at the same time: the Wii goes through the tests one by one
# (wii-net-test.py), Dolphin through the games' suites (run-tests.sh, under
# the Dolphin lock). A test that stops sending for WII_STALL seconds (default
# 300) is given up; if the Wii then no longer answers (a crash or a hang
# leaves it in the test program), its side stops and the rest is noted.
# Results: wii/out/sweep/ (progress.txt, report.md from wii-vs-dolphin.py),
# the Wii's logs in wii/out/hw-logs/<game>/, comparisons with the original in
# wii/out/<game>-wii/. Hours for every game: run it in the background.
# The Wii's tests fast-forward to shortly before their first screenshot
# (resolve_script.py; PORTING.md), Dolphin's run in full; N64RT_FF=0 runs
# the Wii's in full too.
set -uo pipefail

here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
wii="$(cd -- "$here/.." && pwd)"
root="$(cd -- "$wii/.." && pwd)"
py="$root/.venv/bin/python"
sw="$wii/out/sweep"
mkdir -p "$sw"
progress="$sw/progress.txt"
stamp="$sw/.started"
# SWEEP_RESUME=1: carry on the last sweep: Wii tests with a log since it
# started and Dolphin games it finished are skipped.
if [ "${SWEEP_RESUME:-0}" != 1 ]; then
    : >"$progress"
    touch "$stamp"
fi
note() { echo "$(date '+%H:%M') $*" | tee -a "$progress"; }

if [ $# -gt 0 ]; then
    games=("$@")
else
    games=()
    for c in "$wii"/*/game.conf; do
        g="$(basename "$(dirname "$c")")"
        [ -d "$wii/$g/tests" ] || continue
        grep -q '^runtime=' "$c" && continue      # pinned: an older runtime, no network
        case "$g" in nagano|rugrats) continue ;; esac
        games+=("$g")
    done
fi
note "games: ${games[*]}"

# shellcheck disable=SC1091
source "$root/toolchain/env.sh" >/dev/null
for g in "${games[@]}"; do
    make -C "$wii/$g" SHOTS=1 -j"$(nproc)" >/dev/null 2>&1 || { note "build failed: $g"; exit 1; }
done
note "built"

wii_ip="${WII_IP:-$("$py" "$here/wii-net-test.py" --find | head -1)}"
# Not answering now (its Wi-Fi off until the channel is restarted): the
# address it had last, and the wait below.
[ -n "$wii_ip" ] || wii_ip="$(sed -n 's/^.* Wii at //p' "$progress" | tail -1)"
[ -n "$wii_ip" ] || { note "no Wii found (Homebrew Channel's main screen?)"; exit 1; }
note "Wii at $wii_ip"

wii_side() {
    local g t s elf last tmp
    for g in "${games[@]}"; do
        elf="$(sed -n 's/^test_elf=//p' "$wii/$g/game.conf")"
        mkdir -p "$wii/out/hw-logs/$g"
        for s in "$wii/$g"/tests/*.txt; do
            t="$(basename "$s" .txt)"
            if [ "${SWEEP_RESUME:-0}" = 1 ] && grep -q "^.* wii $g/$t: .*screenshots" "$progress"; then
                continue
            fi
            last="$(awk '$1=="shot"{print $2}' "$s" | sort -n | tail -1)"
            tmp="$(mktemp)"
            if ! { N64RT_FF="${N64RT_FF:-1}" "$py" "$here/resolve_script.py" "$s" "$wii/$g/$elf" && echo "quit $((last + 120))"; } >"$tmp"; then
                note "wii $g/$t: script not resolved"; rm -f "$tmp"; continue
            fi
            # Up to WII_WAIT seconds (default 1200) for the Homebrew Channel to be
            # on the network: its Wi-Fi sometimes does not come back after a
            # test, and restarting the channel brings it.
            for try in 1 2; do
                "$py" "$here/wii-net-test.py" --wii "$wii_ip" --port "${WII_NET_PORT:-4300}" --last-shot "$last" \
                    --wiiload-wait "${WII_WAIT:-1200}" \
                    --timeout "${WII_STALL:-300}" "$g" "$wii/$g/${elf%.elf}.dol" "$tmp" "$wii/out/hw-logs/$g/$t.log" \
                    >"$sw/wii-$g-$t.txt" 2>&1
                rc=$?
                # Started but never connected back (its network did not come
                # up): the program goes back to the Homebrew Channel by itself
                # after ten seconds; once more.
                grep -q 'did not connect' "$sw/wii-$g-$t.txt" && [ $try = 1 ] || break
                note "wii $g/$t: did not connect, once more"
                sleep 30
            done
            rm -f "$tmp"
            note "wii $g/$t: $(tail -1 "$sw/wii-$g-$t.txt")"
            if [ $rc -ne 0 ] && grep -q 'wiiload .* failed' "$sw/wii-$g-$t.txt"; then
                note "wii side stopped: the Wii no longer answers (left in a test program?)"
                return
            fi
            # The Homebrew Channel takes a few seconds to listen again.
            sleep 8
        done
    done
    note "wii side done"
}

dolphin_side() {
    local g
    for g in "${games[@]}"; do
        grep -q "^.* dolphin $g: " "$progress" && continue
        flock "$wii/out/.dolphin.lock" "$here/run-tests.sh" "$g" >"$sw/dolphin-$g.txt" 2>&1
        note "dolphin $g: $(grep -c 'PASS' "$sw/dolphin-$g.txt") passed, $(grep -c 'FAIL' "$sw/dolphin-$g.txt") failed"
    done
    note "dolphin side done"
}

# SWEEP_SIDES: both (default), wii, dolphin, or none (only the comparisons).
case "${SWEEP_SIDES:-both}" in
both) wii_side & wpid=$!; dolphin_side; wait "$wpid" ;;
wii) wii_side ;;
dolphin) dolphin_side ;;
none) ;;
esac

# The Wii's runs against the original (references from the Dolphin side's,
# where its script is the same).
for g in "${games[@]}"; do
    tests=()
    for l in "$wii/out/hw-logs/$g"/*.log; do
        [ -f "$l" ] || continue
        t="$(basename "$l" .log)"
        [ -f "$wii/$g/tests/$t.txt" ] || continue
        [ "$l" -nt "$stamp" ] || continue         # this sweep's only
        tests+=("$t")
        if [ -d "$wii/out/$g/$t/ref" ] && [ ! -f "$wii/out/$g-wii/$t/ref/script.txt" ]; then
            mkdir -p "$wii/out/$g-wii/$t"
            cp -r "$wii/out/$g/$t/ref" "$wii/out/$g-wii/$t/"
        fi
    done
    [ ${#tests[@]} -gt 0 ] || continue
    N64RT_HW_LOG="$wii/out/hw-logs/$g" "$here/run-tests.sh" "$g" "${tests[@]}" >"$sw/wii-compare-$g.txt" 2>&1
    note "compared $g on the Wii: ${#tests[@]} tests"
done

"$py" "$here/wii-vs-dolphin.py" "$sw" "${games[@]}" && note "report: $sw/report.md"
