#!/usr/bin/env bash
# Names the functions and source lines in a crash report (the "---- crash" part
# of n64rt-log.txt, which the crash screen writes into the game's folder on the
# SD card).
#
#   wii/tools/crash-lines.sh <n64rt-log.txt> [program.elf]
#
# The program must be the build that crashed: the report's date is its version
# (wii/version.txt). Without one, wii/<game>/<game>-wii.elf is used.
set -euo pipefail
[ $# -ge 1 ] || { sed -n '2,10p' "$0" | sed 's/^# \?//'; exit 1; }
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/../.." && pwd)"
# shellcheck disable=SC1091
source "$root/toolchain/env.sh" >/dev/null
report="$(tac "$1" | sed '/^---- crash/q' | tac)"
grep -q '^---- crash' <<<"$report" || { echo "no crash report in $1"; exit 1; }
game="$(sed -n '1s/^---- crash: \([a-z0-9]*\),.*/\1/p' <<<"$report")"
elf="${2:-$root/wii/$game/$game-wii.elf}"
[ -f "$elf" ] || { echo "no program $elf"; exit 1; }
head -3 <<<"$report"
name() { printf '  %-12s %s  ' "$1" "$2"; powerpc-eabi-addr2line -f -p -s -e "$elf" "0x$2"; }
name pc "$(sed -n 's/.* at pc \([0-9a-f]\{8\}\).*/\1/p' <<<"$report" | head -1)"
name lr "$(sed -n 's/.* lr \([0-9a-f]\{8\}\).*/\1/p' <<<"$report" | head -1)"
# The callers' addresses are where each call returns to: the call is before it.
for a in $(sed -n '/^called from/,$p' <<<"$report" | grep -o '\b8[0-9a-f]\{7\}\b'); do
    name "called from" "$(printf '%08x' $((0x$a - 4)))"
done
