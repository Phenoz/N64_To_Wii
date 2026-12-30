#!/bin/sh
# n64toWii: builds your games for the Wii. Put this file in the folder with
# your N64 ROMs and double-click it (macOS), or run it (Linux). Needs Docker:
# https://www.docker.com/products/docker-desktop/
# Run it again later to update everything.
cd "$(dirname "$0")" || exit 1
if ! command -v docker >/dev/null 2>&1; then
    echo "Docker is not installed: https://www.docker.com/products/docker-desktop/"
    exit 1
fi
if ! docker info >/dev/null 2>&1; then
    echo "Docker is not running (or you may not use it). Start Docker Desktop and run this again."
    exit 1
fi
echo "Building the games whose ROMs are in this folder. The first time takes up to an hour or more."
echo
if docker run --rm --pull always -v n64towii:/work -v "$PWD":/roms ghcr.io/phenoz/n64towii; then
    echo
    echo "Copy everything inside the sd-card folder to your SD card."
else
    echo
    echo "Something went wrong: see the messages above, and the logs folder here."
fi
