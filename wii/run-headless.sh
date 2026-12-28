#!/usr/bin/env bash
# Run a Wii ELF in Dolphin with no window, print the program's log lines and
# save any framebuffer dumps it made as PNGs in wii/shots/.
# Uses a private Dolphin profile (wii/dolphin-user) so your own Dolphin
# settings are untouched.
#
# Usage: wii/run-headless.sh [elf] [seconds] [video-backend]
#   video-backend: Vulkan (default, renders for real) or Null (fastest, no image)
#   N64RT_STOP_AFTER_SHOT=<frame>: stop as soon as that screenshot is in the
#   log instead of always running for the whole time limit.
#   N64RT_STRICT=1: closer to a real Wii, several times slower: memory
#   faults stop the program (MMU), the CPU's data cache is emulated (data
#   the CPU wrote and did not flush is not yet in memory for the GPU, audio
#   or SD hardware), one CPU thread with the GPU in step, exact NaNs, no
#   fastmem. Use it for a pass over key tests, not for every run.
#   N64RT_LANE=<n>: a second Dolphin beside the first, with its own profile and
#   shots in wii/out/lane<n>/ (run-tests.sh makes it).
set -uo pipefail

here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/.." && pwd)"
elf="${1:-$here/hm64/hm64-wii-test.elf}"
secs="${2:-20}"
backend="${3:-Vulkan}"
user="$here/dolphin-user"
shots="$here/shots"
[ -z "${N64RT_LANE:-}" ] || { user="$here/out/lane$N64RT_LANE/dolphin"; shots="$here/out/lane$N64RT_LANE/shots"; }
log="$user/run.log"

# DebugModeEnabled makes Dolphin copy OSReport() output to its log.
if [ -n "${N64RT_STOP_AFTER_SHOT:-}" ]; then
    : >"$log"
    (
        end=$((SECONDS + secs))
        while [ $SECONDS -lt $end ]; do
            sleep 2
            if grep -aq "IMGEND ${N64RT_STOP_AFTER_SHOT}\$" "$log" 2>/dev/null; then
                sleep 1
                pkill -KILL -f "dolphin-emu-nogui.*$user" 2>/dev/null
                break
            fi
        done
    ) &
    watcher=$!
fi
# A run that keeps failing (Dolphin logs every invalid memory access) can
# write gigabytes of log: stop it once the log passes 200 MB.
: >"$log"
(
    while sleep 5; do
        [ "$(stat -c %s "$log" 2>/dev/null || echo 0)" -lt 200000000 ] && continue
        echo "run-headless: log over 200 MB, stopped" >>"$log"
        pkill -KILL -f "dolphin-emu-nogui.*$user" 2>/dev/null
        break
    done
) &
sizeguard=$!
# Dolphin writes the run's sound to Dump/Audio (listen there to check audio).
# Keep only this run's: the files add up to gigabytes over a test suite.
find "$user/Dump/Audio" -maxdepth 1 -name '*dump.wav' -delete 2>/dev/null
strict=()
if [ "${N64RT_STRICT:-0}" = 1 ]; then
    strict=(-C Dolphin.Core.MMU=True -C Dolphin.Core.AccurateCPUCache=True -C Dolphin.Core.CPUThread=False
            -C Dolphin.Core.SyncGPU=True -C Dolphin.Core.AccurateNaNs=True -C Dolphin.Core.Fastmem=False)
fi
# N64RT_DOLPHIN_ARGS: more Dolphin settings, such as
# "-C Dolphin.Core.CPUCore=5" (the cached interpreter: where the JIT only
# warns "Invalid instruction", it names the address of the bad code).
extra=()
[ -n "${N64RT_DOLPHIN_ARGS:-}" ] && read -ra extra <<<"$N64RT_DOLPHIN_ARGS"
# N64RT_GPU=sw: Dolphin's software renderer, which reproduces the Wii GPU's
# own clipping and fixed-point rasterizer instead of handing triangles to the
# PC's GPU (which drew over cracks the Wii shows, PORTING.md). It needs a
# display to present to, so it gets an invisible one (Xvfb, unpacked into
# toolchain/xvfb by wii/tools/get-xvfb.sh).
platform=headless
xvfb_pid=""
if [ "${N64RT_GPU:-}" = sw ]; then
    backend="Software Renderer"
    platform=x11
    xvfb="$root/toolchain/xvfb/usr/bin/Xvfb"
    [ -x "$xvfb" ] || { echo "run-headless: N64RT_GPU=sw needs $xvfb (wii/tools/get-xvfb.sh)"; exit 1; }
    disp=77
    while [ -e "/tmp/.X11-unix/X$disp" ]; do disp=$((disp + 1)); done
    "$xvfb" ":$disp" -screen 0 1024x768x24 -nolisten tcp >/dev/null 2>&1 &
    xvfb_pid=$!
    for _ in 1 2 3 4 5 6 7 8 9 10; do [ -e "/tmp/.X11-unix/X$disp" ] && break; sleep 0.5; done
    export DISPLAY=":$disp"
fi
# Dolphin, when it ends by itself (a program that quits, or stops on the fatal
# error screen), writes its SD card back into WiiSDSync: it renames the folder
# to WiiSDSync.xxx, unpacks a new one, then deletes the old. Killed in the
# middle, it leaves half the games (2026-12-24): the old folder is the good one.
restore_sd() {
    local load="$user/Load"
    [ -d "$load/WiiSDSync.xxx/n64wii" ] || return 0
    rm -rf "${load:?}/WiiSDSync"
    mv "$load/WiiSDSync.xxx" "$load/WiiSDSync"
    echo "(the test SD card folder was left half written: put back)"
}
restore_sd
timeout -s KILL "$secs" flatpak run --filesystem="$root" \
    --command=dolphin-emu-nogui org.DolphinEmu.dolphin-emu \
    -p "$platform" -v "$backend" -u "$user" \
    -C Dolphin.Interface.DebugModeEnabled=True \
    -C Graphics.Hacks.XFBToTextureEnable=False -C Graphics.Hacks.DeferEFBCopies=False \
    -C Dolphin.Core.SIDevice0=6 -C Dolphin.DSP.DumpAudio=True \
    -C Dolphin.Core.WiiSDCard=True -C Dolphin.Core.WiiSDCardEnableFolderSync=True "${strict[@]}" "${extra[@]}" \
    -e "$elf" >"$log" 2>&1
restore_sd
[ -n "${watcher:-}" ] && kill "$watcher" 2>/dev/null
kill "$sizeguard" 2>/dev/null
[ -n "$xvfb_pid" ] && kill "$xvfb_pid" 2>/dev/null

grep -E 'OSREPORT|MEMMAP|Invalid|FATAL' "$log" | grep -v '| IMG' | sed -E 's/^.*\| //' | cut -c1-200 | tail -n 25
"$root/.venv/bin/python" "$here/tools/log2png.py" "$log" "$shots"
echo "(full log: $log)"
