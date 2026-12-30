#!/usr/bin/env bash
# The script file of a test, by name (run-tests.sh, hw-batch.sh, hw-test.sh).
#
#   wii/tools/test_script.sh <game> <test>[+<variant>...]     prints its path
#
# Plain names are wii/<game>/tests/<test>.txt. A variant is the same test with
# a setting on, or fewer screenshots, without a second script to keep:
#   +240p    video=240p
#   +60fps   fps=60 (in-between pictures)
#   +smooth  split=smooth
#   +far     draw=far
#   +speed   three of its screenshots only, the first, the middle and the last:
#            for the frame rate on the Wii, which stalls while it writes one
#   +stamp   every picture's number in its top lines (tools/framedump.py)
# e.g. speed-4p+240p+60fps. A variant runs the port only (the original has no
# such settings) and is written to wii/out/variants/<game>/.
set -euo pipefail
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
wii="$(cd -- "$here/.." && pwd)"
game="${1:?usage: test_script.sh <game> <test>[+<variant>...]}"
name="${2:?usage: test_script.sh <game> <test>[+<variant>...]}"
base="${name%%+*}"
src="$wii/$game/tests/$base.txt"
[ -f "$src" ] || { echo "no test $src" >&2; exit 1; }
[ "$name" != "$base" ] || { echo "$src"; exit 0; }

sets=(); labels=""; speed=0
IFS=+ read -r -a variants <<<"${name#*+}"
for v in "${variants[@]}"; do
    case "$v" in
    240p) sets+=("set video=240p"); labels+=", 240p" ;;
    60fps) sets+=("set fps=60"); labels+=", 60 fps" ;;
    smooth) sets+=("set split=smooth"); labels+=", smooth split screen" ;;
    far) sets+=("set draw=far"); labels+=", far drawing" ;;
    stamp) sets+=("stamp"); labels+=", numbered" ;;
    speed) speed=1; labels+=", three screenshots" ;;
    *) echo "test_script.sh: no variant \"$v\" (240p, 60fps, smooth, far, speed, stamp)" >&2; exit 1 ;;
    esac
done
out="$wii/out/variants/$game/$name.txt"
mkdir -p "$(dirname "$out")"
{
    echo "# port-only"
    echo "# covers: $(sed -n 's/^# *covers: *//p' "$src" | head -1)$labels"
    if [ $speed = 1 ]; then
        shots=($(awk '$1=="shot"{print $2}' "$src" | sort -nu))
        n=${#shots[@]}
        awk -v a="${shots[0]}" -v b="${shots[$((n / 2))]}" -v c="${shots[$((n - 1))]}" \
            '/^# *(covers:|port-only)/ {next} $1=="shot" && $2!=a && $2!=b && $2!=c {next} {print}' "$src"
    else
        awk '/^# *(covers:|port-only)/ {next} {print}' "$src"
    fi
    # (after the test's own "set" lines, which these replace)
    [ ${#sets[@]} -eq 0 ] || printf '%s\n' "${sets[@]}"
} >"$out.$$"
mv "$out.$$" "$out"
echo "$out"
