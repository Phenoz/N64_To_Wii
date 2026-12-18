#!/usr/bin/env bash
# Unpack Xvfb (an invisible X display) into toolchain/xvfb, without root, for
# Dolphin's software renderer (N64RT_GPU=sw, wii/run-headless.sh): that
# renderer presents to a window even when nothing is shown. Ubuntu/Debian:
# the packages come from the system's own apt sources. Its libraries
# (libxfont2, libpixman, xkbcomp, ...) are the desktop's.
set -euo pipefail
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
tc="$(cd -- "$here/../../toolchain" && pwd)"
[ -x "$tc/xvfb/usr/bin/Xvfb" ] && { echo "already there: $tc/xvfb/usr/bin/Xvfb"; exit 0; }
mkdir -p "$tc/debs/xvfb" "$tc/xvfb"
cd "$tc/debs/xvfb"
apt-get download xvfb xserver-common
for d in ./*.deb; do dpkg -x "$d" "$tc/xvfb"; done
"$tc/xvfb/usr/bin/Xvfb" -help >/dev/null 2>&1 || { echo "Xvfb does not start: a library is missing (ldd $tc/xvfb/usr/bin/Xvfb)"; exit 1; }
echo "ok: $tc/xvfb/usr/bin/Xvfb"
