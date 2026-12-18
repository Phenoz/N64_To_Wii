#!/usr/bin/env bash
# Compile the game's C sources for Wii (no runtime yet) and report which
# symbols the Wii runtime still has to provide.
#
# Prerequisite: the decomp has been built once (make in hm64-decomp/), so the
# generated .inc.c files exist and build/src tells us which sources are real.
#
# Usage: wii/hm64/compile-check.sh        (from anywhere)
set -uo pipefail

here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/../.." && pwd)"
source "$root/toolchain/env.sh"

out="$here/build"
mkdir -p "$out"
cd "$root/hm64-decomp"

CFLAGS="-c -O2 -std=gnu89 -funsigned-char -fno-strict-aliasing -fcommon -w -fpermissive
  -mrvl -mcpu=750 -meabi -mhard-float -DTARGET_WII
  -D_LANGUAGE_C -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DSUPPORT_NAUDIO -DNU_SYSTEM
  -DF3DEX_GBI_2 -DN_MICRO -DLANG_JAPANESE=0 -DUSE_EPI -DNDEBUG -D_AUDIOVISIBLE
  -DN_AUDIO -DBUILD_VERSION=7
  -I. -I include -I src -I lib/nusys-1/include -I lib/libultra/include
  -I lib/libultra/include/PR -I lib/libmus/include/PR"

objs=()
ok=0
fail=0
: > "$out/errors.log"
# Only sources the original build actually links (skips stray/unused .c files).
while read -r o; do
    c="${o#build/}"
    c="${c%.o}.c"
    [ -f "$c" ] || continue
    obj="$out/$(echo "$c" | tr / _ | sed 's/\.c$/.o/')"
    if powerpc-eabi-gcc $CFLAGS -o "$obj" "$c" 2>>"$out/errors.log"; then
        ok=$((ok + 1))
        objs+=("$obj")
    else
        fail=$((fail + 1))
        echo "FAIL $c" >>"$out/errors.log"
    fi
done < <(find build/src -name '*.o' | sort)

echo "compiled: $ok ok, $fail failed (details: $out/errors.log)"
[ "$fail" -eq 0 ] || exit 1

powerpc-eabi-ld -r -o "$out/game_all.o" "${objs[@]}" || exit 1
powerpc-eabi-nm -u "$out/game_all.o" | awk '{print $2}' >"$out/undefined.txt"

rom='(ROM_START|ROM_END|_VRAM|_START$|_END$|SegmentRom)'
echo "undefined symbols: $(wc -l <"$out/undefined.txt")"
echo "  ROM/segment address symbols: $(grep -c -E "$rom" "$out/undefined.txt")"
echo "  runtime functions and data:  $(grep -c -v -E "$rom" "$out/undefined.txt")"
grep -v -E "$rom" "$out/undefined.txt" >"$out/runtime-symbols.txt"
echo "  (list: $out/runtime-symbols.txt)"
powerpc-eabi-size "$out/game_all.o"
