#!/usr/bin/env bash
# Run the ORIGINAL ROM in Mupen64Plus (no window) with an n64rt test script and
# save screenshots, as a reference to compare the Wii port against.
#
# Usage: wii/reference/run-reference.sh <script.txt> [output-dir] [video-plugin]
#   Screenshots are taken at the script's "shot <frame>" lines and written as
#   ref-<frame>.png. Frames are game logic steps, counted the same way as in
#   the Wii test build, so ref-N.png and the port's frame-N.png show the same
#   moment. The game's audio output is recorded to ref-audio.wav.
#
# The emulator lives in toolchain/mupen (unpacked Ubuntu packages, nothing is
# installed system-wide). It needs mupen64plus-data's ROM database
# (usr/share/games/mupen64plus/mupen64plus.ini) for each game's save type:
# without it every game gets a 4 kbit EEPROM, and Perfect Dark (16 kbit) finds
# no place to save. `apt download mupen64plus-data` and `dpkg -x` it into
# toolchain/mupen.
set -euo pipefail

here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/../.." && pwd)"
m="$root/toolchain/mupen"
script="$(realpath "$1")"
out="$(realpath -m "${2:-$here/shots}")"
gfx="${3:-mupen64plus-video-glide64mk2}"
# Other games: N64RT_ROM=<rom> N64RT_RAND_ADDR=<hex N64 address of a 32-bit value
# that changes once per game step> (default: Harvest Moon 64 and its rand() state).
rom="${N64RT_ROM:-$root/Harvest Moon 64 (USA).z64}"
lib="$m/usr/lib/x86_64-linux-gnu"

plugin="$here/build/input_script.so"
if [ ! -f "$plugin" ] || [ "$here/input_script.c" -nt "$plugin" ]; then
    mkdir -p "$here/build"
    gcc -O2 -shared -fPIC -I"$m/usr/include/mupen64plus" "$here/input_script.c" -o "$plugin" -ldl
fi
audioplugin="$here/build/audio_capture.so"
if [ ! -f "$audioplugin" ] || [ "$here/audio_capture.c" -nt "$audioplugin" ]; then
    gcc -O2 -shared -fPIC -I"$m/usr/include/mupen64plus" "$here/audio_capture.c" -o "$audioplugin"
fi

frames="$(awk '$1=="shot"{print $2}' "$script" | sort -n | uniq | paste -sd,)"
[ -n "$frames" ] || { echo "script has no shot lines"; exit 1; }

work="$m/run"
mkdir -p "$work/cfg" "$work/shots" "$out"
# One run at a time: every run shares this folder (its screenshots, saves and
# settings), and two at once took each other's screenshots.
exec 9>"$m/run.lock"
flock 9
find "$work/shots" -name '*.png' -delete
# Each run gets a copy of cfg/, so settings a run saves (one game's REF_SET)
# never reach the next game: Perfect Dark's frame-buffer settings were saved
# into cfg/ on 2026-11-30 and blacked out the lower half of Harvest Moon 64's
# farm in every reference after it. cfg/ keeps every video setting at -1, the
# game's default; a game that needs others sets them with ref_set (game.conf).
rm -rf "$work/cfg-run"
cp -r "$work/cfg" "$work/cfg-run"

# A script with a "pak" line gets a Controller Pak in controller 1: the core
# keeps it as an .mpk file in the save folder, fresh for each run unless the
# line says "pak keep".
#
# Save data (EEPROM, SRAM, Flash) always starts empty, as in the Wii test
# build, so a test does not depend on what earlier runs saved.
mkdir -p "$work/save"
grep -q '^pak keep' "$script" || rm -f "$work"/save/*.mpk
rm -f "$work"/save/*.eep "$work"/save/*.sra "$work"/save/*.fla
save_args=(--set "Core[SaveSRAMPath]=$work/save/")
# REF_SET="Section[Key]=value;...": extra mupen64plus settings, for checks
# such as frames copied to RDRAM, as on the N64, for games that read their
# framebuffer.
if [ -n "${REF_SET:-}" ]; then
    IFS=';' read -ra ref_sets <<<"$REF_SET"
    for s in "${ref_sets[@]}"; do save_args+=(--set "$s"); done
fi

# A run that never reaches the script's last frame (the game reset its timer,
# or hung) is stopped after REF_TIMEOUT seconds (default 30 minutes), so it
# cannot fill the disk with audio.
cd "$work"
timeout -s KILL "${REF_TIMEOUT:-1800}" env LD_LIBRARY_PATH="$lib" SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy N64RT_TEST_SCRIPT="$script" \
    N64RT_AUDIO_OUT="$out/ref-audio.wav" \
    "$m/usr/games/mupen64plus" --corelib "$lib/libmupen64plus.so.2" --plugindir "$lib/mupen64plus" \
    --datadir "$m/usr/share/games/mupen64plus" --configdir "$work/cfg-run" --sshotdir "$work/shots" \
    --gfx "$gfx" --audio "$audioplugin" --input "$plugin" --rsp mupen64plus-rsp-hle "${save_args[@]}" \
    "$rom" >"$work/run.log" 2>&1 || { tail -5 "$work/run.log"; exit 1; }
# The script's "peek" lines (memory read at a frame), for comparing with the port.
grep -a '^PEEK' "$work/run.log" >"$out/peeks.txt" || true

# The emulator numbers its screenshots 000, 001, ...: rename by frame.
i=0
for f in $(echo "$frames" | tr ',' ' '); do
    src="$(ls "$work"/shots/*-"$(printf '%03d' "$i")".png 2>/dev/null | head -1)"
    [ -n "$src" ] && mv "$src" "$(printf '%s/ref-%05d.png' "$out" "$f")"
    i=$((i + 1))
done
ls "$out"/ref-*.png
