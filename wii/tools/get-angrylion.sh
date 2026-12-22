#!/usr/bin/env bash
# Build angrylion-rdp-plus, a video plugin that draws as the N64's RDP does,
# pixel for pixel (noise, dithering, coverage, the VI's filters), into the
# reference emulator (toolchain/mupen), for REF_GFX=angrylion
# (run-reference.sh, run-tests.sh). Its source comes from GitHub at a fixed
# commit; it is built with gcc alone (no cmake, no GL headers: it loads
# OpenGL through mupen64plus). It also needs a low-level RSP to run the
# game's graphics microcode: mupen64plus-rsp-z64, from the system's apt
# sources (Ubuntu/Debian), unpacked like the rest of toolchain/mupen.
set -euo pipefail
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
tc="$(cd -- "$here/../../toolchain" && pwd)"
plugdir="$tc/mupen/usr/lib/x86_64-linux-gnu/mupen64plus"
[ -d "$plugdir" ] || { echo "no reference emulator in $tc/mupen (wii/reference/run-reference.sh)"; exit 1; }
commit=9c8b9ed3e7d7f00dff8bc872ccdd3fba1a3673fc   # 2025-01-05

if [ ! -f "$plugdir/mupen64plus-rsp-z64.so" ]; then
    mkdir -p "$tc/debs/rsp-z64"
    (cd "$tc/debs/rsp-z64" && apt-get download mupen64plus-rsp-z64)
    dpkg -x "$tc"/debs/rsp-z64/mupen64plus-rsp-z64_*.deb "$tc/mupen"
fi

src="$tc/angrylion-src"
if [ ! -d "$src/.git" ]; then
    git clone https://github.com/ata4/angrylion-rdp-plus.git "$src"
fi
git -C "$src" fetch --depth 1 origin "$commit" 2>/dev/null || true
git -C "$src" checkout -q "$commit"

short="${commit:0:7}"
sed -e "s/@GIT_BRANCH@/master/" -e "s/@GIT_TAG@/$short/" -e "s/@GIT_COMMIT_HASH@/$short/" \
    -e "s/@GIT_COMMIT_DATE@/2025-01-05/" "$src/src/core/version.h.in" >"$src/src/core/version.h"
b="$src/build"
rm -rf "$b"; mkdir -p "$b"
for f in "$src"/src/core/*.c "$src"/src/output/*.c "$src"/src/plugin/mupen64plus/*.c; do
    gcc -O2 -fPIC -I"$src/src" -c "$f" -o "$b/$(basename "$(dirname "$f")")-$(basename "${f%.c}").o"
done
g++ -std=c++14 -O2 -fPIC -I"$src/src" -c "$src/src/core/parallel.cpp" -o "$b/parallel.o"
g++ -shared -o "$b/mupen64plus-video-angrylion-plus.so" "$b"/*.o -lpthread -ldl
# By copy and rename: a reference run may have the old one loaded.
cp "$b/mupen64plus-video-angrylion-plus.so" "$plugdir/.angrylion.new"
mv "$plugdir/.angrylion.new" "$plugdir/mupen64plus-video-angrylion-plus.so"
echo "ok: $plugdir/mupen64plus-video-angrylion-plus.so"
