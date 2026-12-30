#!/usr/bin/env bash
# Runs inside the Docker image (Dockerfile): builds every supported ROM in
# /roms and puts the SD card's contents in /roms/sd-card (and what the builds
# printed in /roms/logs).
#
#   docker run --rm -it --pull always -v n64towii:/work -v "<your ROM folder>":/roms ghcr.io/phenoz/n64towii
#
# /work is a Docker volume that keeps the decompilations and builds between
# runs (several GB; "docker volume rm n64towii" deletes it). Arguments are
# passed on to setup.sh after /roms.
set -euo pipefail

[ -d /roms ] || { echo 'Mount your ROM folder at /roms:  -v "<folder>":/roms'; exit 1; }
if [ -z "$(ls -A /roms)" ]; then
    echo "The ROM folder looks empty from inside Docker. If it is not, Docker cannot"
    echo "see it: Ubuntu's snap version of Docker only sees folders inside your home"
    echo "folder, so move the ROMs there and run this again."
    exit 1
fi

# This image's scripts and sources over the work copy; the decompilations and
# builds already in it stay.
w=/work/n64toWii
mkdir -p "$w"
cp -a /opt/n64toWii/. "$w/"
mkdir -p "$w/toolchain"
ln -sfn /opt/devkitpro "$w/toolchain/devkitpro"
ln -sfn /opt/venv "$w/.venv"

status=0
N64WII_SD=/roms/sd-card N64WII_LOGS=/roms/logs "$w/setup.sh" /roms "$@" || status=$?
# The files belong to whoever owns the ROM folder, not to the container's root.
for d in sd-card logs; do
    [ ! -d "/roms/$d" ] || chown -R "$(stat -c %u:%g /roms)" "/roms/$d"
done
exit "$status"
