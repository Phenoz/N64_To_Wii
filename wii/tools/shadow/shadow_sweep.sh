#!/usr/bin/env bash
# Take memory dumps of the original through a game's tests, for
# shadow_check.py, and compare the port's C with the original's code on them.
#
#   source toolchain/env.sh
#   wii/tools/shadow/shadow_sweep.sh <game> [test ...]
#
# Uses the scripts run-tests.sh resolved (run the tests once first). Dumps go
# to wii/out/shadow/<game>/ram/<test>/ (8 MB each, DUMPS=3 per test, taken
# just before its screenshots) and stay for the next check; delete them after.
# They are the game's memory: never commit or publish them.
set -u
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/../../.." && pwd)"
game="$1"; shift
conf() { sed -n "s/^$1=//p" "$root/wii/$game/game.conf" | head -1; }
out="$root/wii/out/shadow/$game"
sd="$root/wii/dolphin-user/Load/WiiSDSync/n64wii/$game"
rom="$(ls "$sd"/*.z64 "$sd"/*.n64 2>/dev/null | head -1)"
[ $# -gt 0 ] || set -- $(cd "$root/wii/out/$game" && ls -d */ref/resolved.txt | sed 's,/ref.*,,')
for t in "$@"; do
    from="$root/wii/out/$game/$t/ref/resolved.txt"
    d="$out/ram/$t"
    case "$t" in *+*) continue ;; esac
    grep -q "^pak from" "$from" && continue
    [ -f "$root/wii/$game/tests/$t.txt" ] || continue
    ls "$d"/ram-*.bin >/dev/null 2>&1 && continue
    mkdir -p "$d"
    { cat "$from"
      awk '$1=="shot"{print $2}' "$from" | sort -n | awk -v m="${DUMPS:-3}" '{a[NR]=$1} END{for(i=1;i<=m;i++){k=int(1+(NR-1)*i/m); if(!(k in s)){s[k]=1; print "dump " a[k]-2}}}'
    } >"$d/script.txt"
    N64RT_DUMP_DIR="$d" N64RT_ROM="$rom" N64RT_RAND_ADDR="$(conf tick_addr)" REF_SET="$(conf ref_set)" REF_ROM_SET="$(conf ref_rom_set)" \
        nice "$root/wii/reference/run-reference.sh" "$d/script.txt" "$d/pictures" >"$d/run.txt" 2>&1
    rm -rf "$d/pictures"
    ls "$d"/ram-*.bin >/dev/null 2>&1 || echo "$t: no dump ($d/run.txt)"
done
python3 "$here/shadow_check.py" "$game" "$out"/ram/*/ram-*.bin
