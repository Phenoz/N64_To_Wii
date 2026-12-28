#!/usr/bin/env bash
# Finds where a game, while it plays, does sums whose result the C language
# leaves open and the N64 and the Wii settle in different ways:
#   negative   a negative number with a fraction turned into an unsigned
#              integer. The N64's compiler IDO gave all ones (0xFF, 0xFFFF,
#              0xFFFFFFFF); the Wii's keeps the low bits of the negative
#              integer (-5.0 becomes 0xFB). Only for games built with IDO
#              (ido=yes in game.conf); the others' did as the Wii's does.
#   shift      a shift by more bits than there are: the N64 takes the count's
#              low five bits, the Wii six (shift_count.py in the Makefiles
#              masks them: one that gets here slipped through)
#   division   by zero: the N64 stops, the Wii goes on with any number
#   index      past the end of one of the function's own arrays, with a number
#              only known in play (bounds_check.sh finds the constant ones).
#              The N64's compiler had something unused behind it; here it is
#              another variable (Diddy Kong Racing's shadows with seven
#              corners). ALL=1: global arrays and those in structures too,
#              mostly the decomp's names for parts of one bigger variable,
#              which the port keeps at their N64 addresses.
#
# Usage: wii/tools/number_check.sh <game> [test ...]
#   Builds the game once more with GCC's checks for such sums
#   (-fsanitize=...), beside its normal build, runs its tests (all, or those
#   named) in Dolphin and lists each place with the number and the tests that
#   reached it. Results in wii/out/<game>-numbers/.
#   BUILD_ONLY=1: stop after the build. A build that is there is used again:
#   delete wii/<game>/build/numbers after a change to the source.
#   Take the Dolphin lock (or N64RT_LANE) as for run-tests.sh.
# Fix a place that matters under TARGET_WII: (x < 0 ? 0xFF : (u8)x).
set -u
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/../.." && pwd)"
[ $# -ge 1 ] || { sed -n '2,/^set -u/{/^set -u/!p}' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 2; }
game="$1"; shift
dir="$root/wii/$game"
[ -f "$dir/Makefile" ] || { echo "no such game: $game"; exit 2; }
# shellcheck disable=SC1091
source "$root/toolchain/env.sh" >/dev/null 2>&1
gcc="$(command -v powerpc-eabi-gcc)" || { echo "no powerpc-eabi-gcc: toolchain/env.sh"; exit 2; }
elf="$dir/$game-numbers.elf"
checks=shift-exponent,integer-divide-by-zero,bounds
grep -q '^ido=yes' "$dir/game.conf" && checks="$checks,float-cast-overflow"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
if [ ! -f "$elf" ]; then
    # The compiler the Makefile finds: the real one, with the check on for the
    # game's own files and the reporting function added to the program.
    "$gcc" -O2 -mrvl -mcpu=750 -meabi -mhard-float -c "$here/number_check.c" -o "$tmp/number_check.o" || exit 2
    mkdir "$tmp/bin"
    cat >"$tmp/bin/powerpc-eabi-gcc" <<EOF
#!/usr/bin/env bash
compile=0 out= prev=
for x in "\$@"; do
    [ "\$x" = -c ] && compile=1
    [ "\$prev" = -o ] && out="\$x"
    prev="\$x"
done
if [ \$compile = 1 ]; then
    case "\$out" in
        */build/numbers/game/*|build/numbers/game/*)
            # A source that comes through a pipe gets its name back.
            if [[ " \$* " == *" - "* ]]; then
                name="\${out##*build/numbers/game/}"
                set -o pipefail
                { echo "#line 1 \"\${name%.o}.c\""; sed "s#\"<stdin>\"#\"\${name%.o}.c\"#"; } |
                    "$gcc" "\$@" -fsanitize=$checks
                exit
            fi
            exec "$gcc" "\$@" -fsanitize=$checks ;;
    esac
elif [[ "\$out" == *$game-numbers.elf ]]; then
    exec "$gcc" "\$@" "$tmp/number_check.o"
fi
exec "$gcc" "\$@"
EOF
    chmod +x "$tmp/bin/powerpc-eabi-gcc"
    (
        ulimit -v 4000000
        PATH="$tmp/bin:$PATH" nice -n 19 make -C "$dir" SHOTS=1 RT_CURRENT=1 BUILD=build/numbers \
            TARGET="$game-numbers" -j"${JOBS:-2}" "$game-numbers.elf" >"$root/wii/out-build-$game-numbers.log" 2>&1
    ) || { tail -20 "$root/wii/out-build-$game-numbers.log"; exit 2; }
    rm -f "$root/wii/out-build-$game-numbers.log" "$dir/$game-numbers.dol"
fi
n="$(powerpc-eabi-objdump -d --no-show-raw-insn "$elf" | grep -c 'bl .*<__ubsan_handle_')"
echo "$game: $n sums watched"
[ "${BUILD_ONLY:-0}" = 1 ] && exit 0
N64RT_ELF="$elf" "$here/run-tests.sh" "$game" "$@" >"$tmp/run.txt" 2>&1 || true
cat "$tmp/run.txt" >"$root/wii/out/$game-numbers/run-tests.txt"
grep -aH "NUMBER " "$root/wii/out/$game-numbers"/*/port/run.log |
    sed -E 's#^.*-numbers/([^/]*)/port/run.log:.*NUMBER (.*)$#\1 \2#' |
    python3 "$here/number_places.py" "$dir"
