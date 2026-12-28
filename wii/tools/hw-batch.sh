#!/usr/bin/env bash
# Many tests on the real Wii with one trip of the SD card: no network.
#
#   wii/tools/hw-batch.sh prepare [game[:test,test...] ...]
#       builds the test programs and puts them, the scripts and a queue on
#       the card (sd:/n64wii/batch), with the launcher that runs them
#   (on the Wii: start n64toWii from the Homebrew Channel; the launcher runs
#    the tests one after another by itself and says when the batch is done)
#   wii/tools/hw-batch.sh collect
#       copies the logs back and compares each test with the original, as
#       hw-test.sh collect does (wii/out/<game>-wii/report.md), then the
#       Wii's speed and sound with Dolphin's runs (wii/out/hw-batch/health.md)
#
# A test may be named with settings on, <test>+240p, +60fps, +smooth, +speed
# (tools/test_script.sh). A game without tests named runs all of them. With no games: every game with
# tests and its ROM on the card. A game pinned to a runtime (game.conf
# runtime=) runs its test program on that runtime, unless the runtime is
# too old to log to the card (n64rt-1: left out, as its test programs would
# also use the player's saves); RT_CURRENT=1 takes those on the current one.
#
# The launcher (wii/launcher, sd:/apps/n64wii/boot.dol) runs the queue: it
# copies each script to sd:/n64wii/<game>/test.txt, starts
# sd:/n64wii/<game>-test/boot.dol, which logs to the card ("sdlog") with its
# own save files and comes back to the launcher after its last screenshot
# ("quit"), and moves the log to sd:/n64wii/batch/<game>-<test>.log. A test
# on the fatal error screen goes back to the launcher after 10 s, one whose
# main loop stops after 15 s, and the batch goes on. One that crashes (a CPU
# exception) goes back to the Homebrew Channel: start the launcher again and
# the batch goes on with the next test (each is tried once). Scripts fast-forward to shortly before their first screenshot
# as over the network (N64RT_FF=0: in full). SD=<mount point> (default
# /media/$USER/SD).
set -euo pipefail
export N64RT_FF="${N64RT_FF:-1}"

here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
wii="$(cd -- "$here/.." && pwd)"
root="$(cd -- "$wii/.." && pwd)"
py="$root/.venv/bin/python"
sd="${SD:-/media/$USER/SD}"
batch="$sd/n64wii/batch"
cmd="${1:?usage: hw-batch.sh prepare [game[:test,...] ...] | collect}"
shift
[ -d "$sd/n64wii" ] || { echo "the SD card is not mounted at $sd (set SD=...)"; exit 1; }

case "$cmd" in
prepare)
    specs=("$@")
    if [ ${#specs[@]} -eq 0 ]; then
        for c in "$wii"/*/game.conf; do
            g="$(basename "$(dirname "$c")")"
            ls "$wii/$g"/tests/*.txt >/dev/null 2>&1 || continue
            specs+=("$g")
        done
    fi
    # shellcheck disable=SC1091
    source "$root/toolchain/env.sh" >/dev/null
    rm -rf "$batch"
    mkdir -p "$batch"
    : >"$batch/queue.txt"
    count=0
    frames=0
    for spec in "${specs[@]}"; do
        g="${spec%%:*}"
        conf="$wii/$g/game.conf"
        [ -f "$conf" ] || { echo "$g: no such game"; exit 1; }
        pin="$(sed -n 's/^runtime=//p' "$conf")"
        if [ -n "$pin" ] && [ "${RT_CURRENT:-0}" != 1 ] &&
            ! git -C "$root" grep -q sdlog "$pin" -- wii/n64rt/plat_wii.c 2>/dev/null; then
            echo "$g: left out (pinned to $pin, which cannot log to the card; RT_CURRENT=1 takes it)"
            continue
        fi
        if [ ! -f "$sd/n64wii/$g/$g.z64" ]; then
            echo "$g: left out (no ROM on the card: n64wii/$g/$g.z64)"
            continue
        fi
        if [ "$spec" = "$g" ]; then
            tests=()
            for s in "$wii/$g"/tests/*.txt; do tests+=("$(basename "$s" .txt)"); done
        else
            IFS=, read -r -a tests <<<"${spec#*:}"
        fi
        make -C "$wii/$g" SHOTS=1 -j"$(nproc)" >/dev/null
        elf="$(sed -n 's/^test_elf=//p' "$conf")"
        # The release under the test's name ran the plain game on the Wii, no
        # script and no log (Hybrid Heaven, 2026-12-23): only the test build
        # has the screenshot code.
        grep -aq IMGEND "$wii/$g/${elf%.elf}.dol" || { echo "$g: ${elf%.elf}.dol is not a test build"; exit 1; }
        mkdir -p "$sd/n64wii/$g-test"
        cp "$wii/$g/${elf%.elf}.dol" "$sd/n64wii/$g-test/boot.dol"
        for t in "${tests[@]}"; do
            s="$("$here/test_script.sh" "$g" "$t")" || exit 1
            last="$(awk '$1=="shot"{print $2}' "$s" | sort -n | tail -1)"
            if ! { echo "sdlog"; "$py" "$here/resolve_script.py" "$s" "$wii/$g/$elf"; echo "quit $((last + 120))"; } \
                >"$batch/$g-$t.txt"; then
                echo "$g/$t: script not resolved, left out"
                rm -f "$batch/$g-$t.txt"
                continue
            fi
            echo "$g $t" >>"$batch/queue.txt"
            count=$((count + 1))
            frames=$((frames + last + 120))
        done
        echo "$g: ${#tests[@]} test(s)"
    done
    [ "$count" -gt 0 ] || { echo "no tests to run"; rm -rf "$batch"; exit 1; }
    # The launcher that runs the queue.
    make -C "$wii/launcher" >/dev/null
    mkdir -p "$sd/apps/n64wii"
    cmp -s "$wii/launcher/n64wii.dol" "$sd/apps/n64wii/boot.dol" || cp "$wii/launcher/n64wii.dol" "$sd/apps/n64wii/boot.dol"
    sync
    # Fast-forwarding, much of a test goes by quicker than this (a frame is
    # a 30th of a second in most games), plus about 20 s to start each program.
    echo "Ready: $count tests, at most about $(((frames / 30 + count * 20) / 60)) minutes."
    echo "On the Wii: start n64toWii from the Homebrew Channel; the batch starts by itself"
    echo "and the launcher says when it is done. Then: wii/tools/hw-batch.sh collect"
    ;;
collect)
    [ -f "$batch/queue.txt" ] || { echo "no test batch on the card ($batch)"; exit 1; }
    declare -A per_game
    games=()
    missing=0
    while read -r g t; do
        [ -n "$g" ] || continue
        if [ -f "$batch/$g-$t.log" ]; then
            mkdir -p "$wii/out/hw-logs/$g"
            cp "$batch/$g-$t.log" "$wii/out/hw-logs/$g/$t.log"
            [ -n "${per_game[$g]:-}" ] || games+=("$g")
            per_game[$g]="${per_game[$g]:-} $t"
        else
            how="$(grep "^end $g $t " "$batch/progress.txt" 2>/dev/null | tail -1 | cut -d' ' -f4- || true)"
            grep -q "^start $g $t\$" "$batch/progress.txt" 2>/dev/null || how="not run"
            echo "$g/$t: no log (${how:-no end recorded})"
            missing=$((missing + 1))
        fi
    done <"$batch/queue.txt"
    # Kept for a look: what the launcher recorded.
    mkdir -p "$wii/out/hw-batch"
    cp "$batch/queue.txt" "$wii/out/hw-batch/"
    cp "$batch/progress.txt" "$wii/out/hw-batch/" 2>/dev/null || true
    for g in "${games[@]}"; do
        # shellcheck disable=SC2086
        N64RT_HW_LOG="$wii/out/hw-logs/$g" "$here/run-tests.sh" "$g" ${per_game[$g]} || true
    done
    # Speed, sound and lock-ups next to Dolphin's runs (wii/tools/hwhealth.py).
    specs=()
    for g in "${games[@]}"; do t="${per_game[$g]# }"; specs+=("$g:${t// /,}"); done
    [ ${#specs[@]} -eq 0 ] || "$py" "$here/hwhealth.py" --out "$wii/out/hw-batch/health.md" "${specs[@]}" || true
    # The card is back to normal: no queue for the launcher to run.
    rm -rf "$batch"
    for g in "${games[@]}"; do rm -f "$sd/n64wii/$g/test.txt"; done
    sync
    echo
    echo "$((${#games[@]})) game(s) compared, $missing test(s) without a log; reports: wii/out/<game>-wii/report.md"
    ;;
*)
    echo "usage: hw-batch.sh prepare [game[:test,...] ...] | collect"
    exit 1
    ;;
esac
