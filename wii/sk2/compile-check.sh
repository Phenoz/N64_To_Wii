#!/usr/bin/env bash
# Snowboard Kids 2: compile every decomp source for the Wii's CPU (no linking)
# and report what fails and which outside symbols the game needs. A progress
# check for the port while there is no full build yet.
#
#   git clone https://github.com/cdlewis/snowboardkids2-decomp.git sk2-decomp
#   (cd sk2-decomp && git submodule update --init lib/ultralib lib/libmus lib/f3dex2)
#   source toolchain/env.sh && wii/sk2/compile-check.sh
#
# Findings at decomp commit 15bbeac (2026-10-22), US ROM sha1
# 5ce896fd64276948bc2b8cccd8cd51c25a9f32aa:
#  - 163 C files, 100% decompiled, built with KMC GCC like Harvest Moon 64.
#  - Everything compiles except 23 files that include headers the decomp
#    generates from the ROM (generated/model_gfx.h, asset sizes, course
#    definitions). Those need the decomp to be built from the user's ROM first.
#  - The source pins variables to MIPS registers for matching; that is removed
#    here with a sed filter (and -DCC_CHECK, the decomp's own switch), so the
#    decomp needs no patch for it.
#  - Raw libultra (threads, message queues, its own scheduler), not NuSystem:
#    needs wii/n64rt/shim_libultra.c. Also uses libmus on the classic audio
#    library (alSyn*, not n_alSyn*), F3DEX2 plus S2DEX microcode (S2DEX is not
#    implemented in the runtime yet), perspective 3D, EEPROM saves, Controller
#    Pak and Rumble Pak calls, and code overlays loaded from ROM at run time
#    (*_OVERLAY_VRAM symbols), which a native build must link statically.
set -uo pipefail
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/../.." && pwd)"
d="$root/sk2-decomp"
out="$here/build/check"
mkdir -p "$out"

FL="-O2 -std=gnu89 -funsigned-char -fno-strict-aliasing -fno-common -w
    -ftrivial-auto-var-init=zero -ffp-contract=off -mrvl -mcpu=750 -meabi -mhard-float
    -D_LANGUAGE_C -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -D__USE_ISOC99 -DF3DEX_GBI_2 -DNDEBUG
    -D_FINALROM -DNON_MATCHING -DAVOID_UB -DCC_CHECK=1 -DTARGET_WII
    -Iinclude -Ilib/ultralib/include -Ilib/ultralib/include/PR -Ilib/libmus/include/PR
    -Ilib/libmus/src -Ilib/f3dex2/PR -Isrc -Iassets/courses -Iassets/modelpayload -Ibuild/include"

cd "$d"
ok=0; bad=0; : > "$out/errors.txt"
for f in $(find src -name '*.c' | sort); do
    o="$out/$(echo "$f" | tr '/' '_').o"
    if sed -E 's/__asm__\("\$?[a-z0-9]+"\)//g; s/__asm__ volatile\("" *: *: *: *[^)]*\)/(void)0/g' "$f" |
        powerpc-eabi-gcc $FL -I"$(dirname "$f")" -x c -c - -o "$o" 2>>"$out/errors.txt"; then
        ok=$((ok + 1))
    else
        bad=$((bad + 1)); echo "FAIL $f" >> "$out/errors.txt"; rm -f "$o"
    fi
done
echo "compiled $ok, failed $bad"
grep "^FAIL" "$out/errors.txt" | sed 's/^FAIL /  /'
grep -h "error:" "$out/errors.txt" | sed 's/.*error: //' | sort | uniq -c | sort -rn | head -8

powerpc-eabi-nm -g --defined-only "$out"/*.o | awk 'NF==3{print $3}' | sort -u > "$out/defined.txt"
powerpc-eabi-nm -u "$out"/*.o | awk 'NF==2{print $2}' | sort -u > "$out/undefined.txt"
comm -23 "$out/undefined.txt" "$out/defined.txt" > "$out/needed.txt"
echo "outside symbols needed: $(wc -l < "$out/needed.txt") (list: $out/needed.txt)"
echo "library functions among them:"
grep -E '^(os|__os|al[A-Z]|gu[A-Z]|Mus|sinf|cosf|sqrtf|__cosf|__sinf)' "$out/needed.txt" | tr '\n' ' '; echo
