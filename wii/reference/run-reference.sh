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
# The video plugin: glide64mk2 by default (fast; draws from the display
# lists, high level). REF_GFX=angrylion (or a third argument) draws as the
# N64's RDP does, pixel for pixel, with its per-pixel noise, dithering and
# coverage: angrylion-rdp-plus, built from source into toolchain/mupen
# (PORTING.md, "Reference emulator"). It needs the RSP to run the game's
# graphics microcode itself, so the high-level RSP hands display lists to
# the low-level z64 RSP (mupen64plus-rsp-z64, unpacked like the rest);
# sound stays high-level, as with glide64mk2. About as fast as glide64mk2
# under the interpreter (Hybrid Heaven, 2026-12-20).
gfx="${3:-${REF_GFX:-glide64mk2}}"
case "$gfx" in angrylion) gfx=mupen64plus-video-angrylion-plus ;; glide64mk2) gfx=mupen64plus-video-glide64mk2 ;; esac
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

# Each run works in a folder of its own (toolchain/mupen/run-<n>: screenshots,
# saves, settings), REF_JOBS of them at once (default 3); more wait their turn.
# They shared one folder until 2026-12-24, one run at a time.
jobs="${REF_JOBS:-3}"
work=""
while [ -z "$work" ]; do
    for n in $(seq "$jobs"); do
        exec 9>"$m/run-$n.lock"
        if flock -n 9; then work="$m/run-$n"; break; fi
    done
    [ -n "$work" ] || sleep 2
done
mkdir -p "$work/cfg" "$work/shots" "$out"
# The settings every run starts from: those of the shared folder.
if [ -d "$m/run/cfg" ]; then rm -rf "$work/cfg"; cp -r "$m/run/cfg" "$work/cfg"; fi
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
# "pak from <test>": the pak another test left (run-tests.sh passes it as
# REF_PAK, under the core's own file name REF_PAK_NAME).
if [ -n "${REF_PAK:-}" ]; then
    [ -f "$REF_PAK" ] && [ -n "${REF_PAK_NAME:-}" ] || { echo "no pak $REF_PAK to start from"; exit 1; }
    cp "$REF_PAK" "$work/save/$REF_PAK_NAME"
fi
rm -f "$work"/save/*.eep "$work"/save/*.sra "$work"/save/*.fla
save_args=(--set "Core[SaveSRAMPath]=$work/save/")
if [ "$gfx" = mupen64plus-video-angrylion-plus ]; then
    [ -f "$lib/mupen64plus/$gfx.so" ] || { echo "angrylion-rdp-plus is not built (PORTING.md, \"Reference emulator\")"; exit 1; }
    save_args+=(--set "Rsp-HLE[DisplayListToGraphicsPlugin]=False"
        --set "Rsp-HLE[RspFallback]=$lib/mupen64plus/mupen64plus-rsp-z64.so")
fi
# REF_SET="Section[Key]=value;...": extra mupen64plus settings, for checks
# such as frames copied to RDRAM, as on the N64, for games that read their
# framebuffer.
if [ -n "${REF_SET:-}" ]; then
    IFS=';' read -ra ref_sets <<<"$REF_SET"
    for s in "${ref_sets[@]}"; do save_args+=(--set "$s"); done
fi

# REF_ROM_SET="Key=value;...": settings mupen64plus reads only from its ROM
# database (mupen64plus.ini), set in this ROM's entry of a copy made for the
# run: DisableExtraMem=1 runs the original without the Expansion Pak (as the
# Wii builds that give the game 4 MB; the core has no setting for it).
# Hybrid Heaven and Hot Wheels also need the interpreter and one count per
# instruction (REF_SET="Core[R4300Emulator]=1;Core[CountPerOp]=1"): with
# the recompiler's defaults Hybrid Heaven's demo ran ahead of the console.
datadir="$m/usr/share/games/mupen64plus"
if [ -n "${REF_ROM_SET:-}" ]; then
    rm -rf "$work/data-run"
    cp -r "$datadir" "$work/data-run"
    datadir="$work/data-run"
    REF_ROM_MD5="$(md5sum "$rom" | cut -d' ' -f1 | tr a-f A-F)" python3 - "$datadir/mupen64plus.ini" <<'PY'
import os, sys
path = sys.argv[1]
md5 = os.environ["REF_ROM_MD5"]
sets = [kv.strip() for kv in os.environ["REF_ROM_SET"].split(";") if kv.strip()]
keys = {kv.split("=", 1)[0] for kv in sets}
lines = open(path, encoding="latin-1").read().split("\n")
out, inside, found = [], False, False
for line in lines:
    if line.startswith("["):
        inside = line.strip() == f"[{md5}]"
        out.append(line)
        if inside:
            found = True
            out += sets
        continue
    if inside and line.split("=", 1)[0] in keys:
        continue
    out.append(line)
if not found:
    out += ["", f"[{md5}]", "GoodName=reference run"] + sets
open(path, "w", encoding="latin-1").write("\n".join(out))
PY
fi

# A run that never reaches the script's last frame (the game reset its timer,
# or hung) is stopped after REF_TIMEOUT seconds (default 30 minutes), so it
# cannot fill the disk with audio.
cd "$work"
# As fast as the PC allows: the emulated clock counts instructions, not real
# time, so the run comes out the same. REF_REALTIME=1 keeps the console's speed.
speed=(--nospeedlimit)
[ "${REF_REALTIME:-0}" = 1 ] && speed=(--verbose)
timeout -s KILL "${REF_TIMEOUT:-1800}" env LD_LIBRARY_PATH="$lib" SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy N64RT_TEST_SCRIPT="$script" \
    N64RT_AUDIO_OUT="$out/ref-audio.wav" \
    "$m/usr/games/mupen64plus" "${speed[@]}" --corelib "$lib/libmupen64plus.so.2" --plugindir "$lib/mupen64plus" \
    --datadir "$datadir" --configdir "$work/cfg-run" --sshotdir "$work/shots" \
    --gfx "$gfx" --audio "$audioplugin" --input "$plugin" --rsp mupen64plus-rsp-hle "${save_args[@]}" \
    "$rom" >"$work/run.log" 2>&1 || { tail -5 "$work/run.log"; exit 1; }
# The script's "peek" lines (memory read at a frame), for comparing with the port.
grep -a '^PEEK\|^BREAK' "$work/run.log" >"$out/peeks.txt" || true
# A test with a pak keeps the pak it ends with (ref/pak.mpk, its name in
# pak.name), for a test that starts from it ("pak from <test>").
if grep -q '^pak' "$script"; then
    rm -f "$out/pak.mpk" "$out/pak.name"
    pak="$(ls -t "$work"/save/*.mpk 2>/dev/null | head -1)"
    [ -n "$pak" ] && cp "$pak" "$out/pak.mpk" && basename "$pak" >"$out/pak.name"
fi

# The emulator numbers its screenshots 000, 001, ...: rename by frame.
i=0
for f in $(echo "$frames" | tr ',' ' '); do
    src="$(ls "$work"/shots/*-"$(printf '%03d' "$i")".png 2>/dev/null | head -1)"
    [ -n "$src" ] && mv "$src" "$(printf '%s/ref-%05d.png' "$out" "$f")"
    i=$((i + 1))
done
ls "$out"/ref-*.png
