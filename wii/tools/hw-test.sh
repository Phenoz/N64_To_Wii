#!/usr/bin/env bash
# Run a test script on a real Wii and compare it like a Dolphin run.
#
#   wii/tools/hw-test.sh prepare <game> <test>   build the test program and put it, with the
#                                                script, on the SD card
#   (on the Wii: start "<game>-test" from the launcher, let it run until it
#    stops changing, then return to the launcher and bring the card back)
#   wii/tools/hw-test.sh collect <game> <test>   copy the Wii's log back and compare it with the
#                                                original (wii/out/<game>-wii/report.md)
#
# Or over the network, with the card left in the Wii:
#   wii/tools/hw-test.sh net <game> <test> [test ...]
# (WII_IP=<address> if it cannot find the Wii by itself.) The Wii waits on the Homebrew Channel's main screen. Each test program goes
# there by wiiload, fetches its script from this PC and sends its log back
# (wii/tools/wii-net-test.py), quits back to the Homebrew Channel after its
# last screenshot, and is compared as "collect" does. The ROM is the one on
# the Wii's card (n64wii/<game>/<game>.z64). WII_NET_PORT (default 4300) must
# be open on this PC's firewall.
#
# The test program writes its log, screenshots included, to
# n64wii/<game>/test-run.log on the card ("sdlog" in the script), and uses its
# own save files (<game>-test.sra / .mpk), so the player's saves are not
# touched. SD=<mount point> (default /media/$USER/SD).
#
# Over the network, tests fast-forward to shortly before their first
# screenshot (resolve_script.py, PORTING.md); N64RT_FF=0 runs them in full.
set -euo pipefail
export N64RT_FF="${N64RT_FF:-1}"

here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
wii="$(cd -- "$here/.." && pwd)"
root="$(cd -- "$wii/.." && pwd)"
sd="${SD:-/media/$USER/SD}"
cmd="${1:?usage: hw-test.sh prepare|collect|net <game> <test>}"
game="${2:?game}"
test="${3:?test}"
script="$wii/$game/tests/$test.txt"
[ -f "$script" ] || { echo "no script $script"; exit 1; }
[ "$cmd" = net ] || [ -d "$sd/n64wii" ] || { echo "the SD card is not mounted at $sd (set SD=...)"; exit 1; }
# Pokes by symbol name are resolved per side by run-tests.sh; not here.
no_named_pokes() {
    if awk '$1=="poke"||$1=="pokeb"{if ($3 !~ /^[0-9a-fA-F]+$/) bad=1} END{exit !bad}' "$1"; then
        echo "$(basename "$1" .txt) pokes a variable by name: give it an address for a hardware run"
        exit 1
    fi
}

case "$cmd" in
net)
    wii_ip="${WII_IP:-}"
    if [ -z "$wii_ip" ]; then
        # Look for the Homebrew Channel on this PC's home networks.
        echo "looking for the Wii (on the Homebrew Channel's main screen)..."
        found="$("$root/.venv/bin/python" "$here/wii-net-test.py" --find)"
        case "$(printf '%s' "$found" | grep -c .)" in
        1) wii_ip="$found"; echo "found it at $wii_ip" ;;
        0) echo "no Wii found: is it on the Homebrew Channel's main screen, connected to your network? (or set WII_IP=<address>)"; exit 1 ;;
        *) echo "more than one answered: $(echo $found); set WII_IP=<address>"; exit 1 ;;
        esac
    fi
    source "$root/toolchain/env.sh" >/dev/null
    make -C "$wii/$game" SHOTS=1 -j"$(nproc)" >/dev/null
    elf="$(sed -n 's/^test_elf=//p' "$wii/$game/game.conf")"
    mkdir -p "$wii/out/hw-logs/$game"
    shift 2
    for t in "$@"; do
        s="$wii/$game/tests/$t.txt"
        [ -f "$s" ] || { echo "no script $s"; exit 1; }
        last="$(awk '$1=="shot"{print $2}' "$s" | sort -n | tail -1)"
        # Named addresses get the test build's numbers; back to the Homebrew
        # Channel after the last screenshot, for the next test.
        tmp="$(mktemp)"
        { "$root/.venv/bin/python" "$here/resolve_script.py" "$s" "$wii/$game/$elf"; echo "quit $((last + 120))"; } >"$tmp"
        echo "== $game/$t on the Wii (last screenshot: frame $last)"
        # A run that never connects must not be compared from the last one's log.
        rm -f "$wii/out/hw-logs/$game/$t.log"
        rc=0
        "$root/.venv/bin/python" "$here/wii-net-test.py" --wii "$wii_ip" --port "${WII_NET_PORT:-4300}" \
            --last-shot "$last" "$game" "$wii/$game/${elf%.elf}.dol" "$tmp" "$wii/out/hw-logs/$game/$t.log" || rc=$?
        rm -f "$tmp"
        # The Homebrew Channel showing an error (2), or the Wii's Wi-Fi too
        # bad to try (3): the tests after this one would go the same way.
        if [ "$rc" = 2 ] || [ "$rc" = 3 ]; then
            echo "stopping here: the remaining tests were not run"
            break
        fi
        # The Homebrew Channel takes a few seconds to listen again.
        sleep 8
    done
    N64RT_HW_LOG="$wii/out/hw-logs/$game" "$here/run-tests.sh" "$game" "$@"
    ;;
prepare)
    no_named_pokes "$script"
    [ -f "$sd/n64wii/$game/$game.z64" ] || { echo "no ROM on the card: $sd/n64wii/$game/$game.z64"; exit 1; }
    source "$root/toolchain/env.sh" >/dev/null
    make -C "$wii/$game" SHOTS=1 -j"$(nproc)" >/dev/null
    elf="$(sed -n 's/^test_elf=//p' "$wii/$game/game.conf")"
    mkdir -p "$sd/n64wii/$game-test"
    cp "$wii/$game/${elf%.elf}.dol" "$sd/n64wii/$game-test/boot.dol"
    { echo "sdlog"; cat "$script"; } >"$sd/n64wii/$game/test.txt"
    rm -f "$sd/n64wii/$game/test-run.log"
    sync
    echo "Ready: on the Wii, start \"$game-test\" from the launcher and let it run"
    echo "(the last screenshot is frame $(awk '$1=="shot"{print $2}' "$script" | sort -n | tail -1)),"
    echo "then go back to the launcher and run: wii/tools/hw-test.sh collect $game $test"
    ;;
collect)
    log="$sd/n64wii/$game/test-run.log"
    [ -f "$log" ] || { echo "no $log: was the test run on the Wii?"; exit 1; }
    mkdir -p "$wii/out/hw-logs/$game"
    cp "$log" "$wii/out/hw-logs/$game/$test.log"
    echo "copied $(wc -l <"$log") lines"
    N64RT_HW_LOG="$wii/out/hw-logs/$game" "$here/run-tests.sh" "$game" "$test"
    ;;
*)
    echo "usage: hw-test.sh prepare|collect|net <game> <test>"
    exit 1
    ;;
esac
