#!/usr/bin/env bash
# Build the Wii ports of YOUR OWN ROMs: fetch the toolchains and each game's
# decompilation, build them, and put everything for the SD card in sd-card/.
#
#   ./setup.sh "/path/to/your ROM.z64"         one game
#   ./setup.sh /path/to/your/roms/             every supported ROM in a folder
#   ./setup.sh a.z64 b.v64 /more/roms/         any mix of files and folders
#
# Then copy the contents of sd-card/ to the root of your SD card (it holds
# the launcher, the games and your ROMs, each where the launcher looks).
# ROMs in any byte order (.z64, .v64, .n64), or in a .zip, are taken; others
# are listed and skipped. Running it again rebuilds only what changed.
#
# Each game is recognised from the ROM's checksum. Supported (US versions;
# README.md lists how far each port is):
#   Harvest Moon 64             sha1 90631460f1876a14849df0541d534012b410a34c
#   Snowboard Kids 2            sha1 5ce896fd64276948bc2b8cccd8cd51c25a9f32aa
#   Snowboard Kids              sha1 1583bacc9046a360df8ea4d536942155247e154c
#   Pilotwings 64               sha1 ec771aedf54ee1b214c25404fb4ec51cfd43191a
#   Diddy Kong Racing (Rev 1)   sha1 6d96743d46f8c0cd0edb0ec5600b003c89b93755
#   Perfect Dark (Rev 1)        sha1 af8788ac4d1a57260eae9c53ffe851fcf2a3319b
#   Banjo-Kazooie               sha1 1fe1632098865f639e22c11b9a81ee8f29c75d7a
#   BattleTanx                  sha1 535860d941738ac1210c20a9b80114fea0e0ff17
#   BattleTanx: Global Assault  sha1 805248fb0a0ee694cad8d7dc927b631d860dd8cf
#   Goemon's Great Adventure    sha1 9f9e860816f9e2a68bb5f4f56086e0c7450c64d7
#   Tony Hawk's Pro Skater      sha1 4900b6c92fb8df1765e91e891dccc525bb102fe1
#   Turok 2: Seeds of Evil      sha1 fb0400f21e3f043939ab56500c7b12a3231006f1
#                               (the first release, not Rev 1)
#   Donald Duck: Goin' Quackers sha1 f992a60c6e28ba818900e008faab01739715ae74
#                               (or e31a7567d408c890065029ba537f830765b17d94)
#   Scooby-Doo! Classic Creep Capers
#                               sha1 44dc4f2a148e56fe8088805cb5a860dbc3a638e2
#                               (Rev 1, version 1.1)
#   Jeopardy!                   sha1 c5bcf3eff6bcdd9e7846ce5fd5db3095db9c58ed
#   Wheel of Fortune            sha1 b51b28660699bf029f862f51c319a5962fe9de9b
#   Rugrats: Scavenger Hunt     sha1 fb2a62f1625630d6f0beb5fd00a32e12155d50e8
#   Elmo's Letter Adventure     sha1 97777ca06f4e8aff8f1e95033cc8d3833be40f76
#   Elmo's Number Journey       sha1 7195ea96d9fe5de065af61f70d55c92c8ee905e6
#
# Nothing from the games is in this repository. The ROM you pass is used
# locally: the decompilation's build splits it and checks that it can rebuild
# it byte for byte, and the Wii build is compiled from that source tree.
#
# Needs Ubuntu 24.04 or newer, or Debian 13 (or the Docker image: Dockerfile)
# with git, make, patch, gcc, g++, python3 (3.12 or newer), python3-venv, wget,
# curl, xxd; Banjo-Kazooie also Rust (cargo). Snowboard Kids' clang 18, Banjo's
# MIPS gcc and Diddy Kong Racing's PCRE2 headers are unpacked here when the
# system has none (with apt download). Everything else is fetched or built
# inside this folder; no root access is used.
set -euo pipefail

root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
say() { printf '\n== %s\n' "$*"; }

# git with retries for what goes over the network: a clone timing out once
# (it happens with GitHub) shouldn't fail a game. A failed clone removes
# the folder it made, so trying again is safe.
git() {
    local a net=0 i
    for a in "$@"; do case "$a" in clone|fetch|submodule|pull) net=1; break ;; esac; done
    [ "$net" = 1 ] || { command git "$@"; return; }
    for i in 1 2 3; do
        command git "$@" && return 0
        [ "$i" = 3 ] && return 1
        echo "  (git failed, network trouble? trying again in $((i * 20)) s)" >&2
        sleep $((i * 20))
    done
}

# identify <sha1>: sets game, title and cart (the cartridge's code and version
# in the ROM's header), or why (and fails).
identify() {
case "$1" in
    90631460f1876a14849df0541d534012b410a34c) game=hm64; title="Harvest Moon 64"; cart="NYWE 0" ;;
    5ce896fd64276948bc2b8cccd8cd51c25a9f32aa) game=sk2; title="Snowboard Kids 2"; cart="NK2E 0" ;;
    1583bacc9046a360df8ea4d536942155247e154c) game=sk1; title="Snowboard Kids"; cart="NSKE 0" ;;
    ec771aedf54ee1b214c25404fb4ec51cfd43191a) game=pw64; title="Pilotwings 64"; cart="NPWE 0" ;;
    6d96743d46f8c0cd0edb0ec5600b003c89b93755) game=dkr; title="Diddy Kong Racing"; cart="NDYE 1" ;;
    af8788ac4d1a57260eae9c53ffe851fcf2a3319b) game=pd; title="Perfect Dark"; cart="NPDE 1" ;;
    535860d941738ac1210c20a9b80114fea0e0ff17) game=bt1; title="BattleTanx"; cart="NBXE 0" ;;
    805248fb0a0ee694cad8d7dc927b631d860dd8cf) game=bt2; title="BattleTanx: Global Assault"; cart="NBQE 0" ;;
    1fe1632098865f639e22c11b9a81ee8f29c75d7a) game=bk; title="Banjo-Kazooie"; cart="NBKE 0" ;;
    9f9e860816f9e2a68bb5f4f56086e0c7450c64d7) game=gga; title="Goemon's Great Adventure"; cart="NGME 0" ;;
    4900b6c92fb8df1765e91e891dccc525bb102fe1) game=thps; title="Tony Hawk's Pro Skater"; cart="NTFE 1" ;;
    fb0400f21e3f043939ab56500c7b12a3231006f1) game=turok2; title="Turok 2: Seeds of Evil"; cart="NT2E 0" ;;
    # (a 20 MB game: some copies are filled up to 32 MB)
    e31a7567d408c890065029ba537f830765b17d94|f992a60c6e28ba818900e008faab01739715ae74) game=ddgq; title="Donald Duck: Goin' Quackers"; cart="NDQE 0" ;;
    44dc4f2a148e56fe8088805cb5a860dbc3a638e2) game=scooby; title="Scooby-Doo! Classic Creep Capers"; cart="NSYE 1" ;;
    c5bcf3eff6bcdd9e7846ce5fd5db3095db9c58ed) game=jeopardy; title="Jeopardy!"; cart="NJOE 0" ;;
    b51b28660699bf029f862f51c319a5962fe9de9b) game=wof; title="Wheel of Fortune"; cart="NWFE 0" ;;
    fb2a62f1625630d6f0beb5fd00a32e12155d50e8) game=rugrats; title="Rugrats: Scavenger Hunt"; cart="NRGE 0" ;;
    97777ca06f4e8aff8f1e95033cc8d3833be40f76) game=elmola; title="Sesame Street: Elmo's Letter Adventure"; cart="NELE 0" ;;
    7195ea96d9fe5de065af61f70d55c92c8ee905e6) game=elmonj; title="Sesame Street: Elmo's Number Journey"; cart="NENE 0" ;;
    94913a07e49005ffd43dfdfa16ff5862bdb93748) game=hwtr; title="Hot Wheels Turbo Racing"; cart="NHWE 0" ;;
    16dbc21620b52deab5c5abf8a309ac60adfbee85) game=hh; title="Hybrid Heaven"; cart="NHVE 0" ;;
    *)  why="not one of the supported games (US versions; the list is at the top of setup.sh)"
        return 1 ;;
esac
}

# explain <big-endian ROM>: a clearer why for a ROM identify does not know:
# another country's or another version of a supported game, or a changed copy.
explain() {
    local code rev line name need country
    code="$(od -An -c -j59 -N4 "$1" | tr -cd 'A-Z0-9')"
    rev="$(od -An -tu1 -j63 -N1 "$1" | tr -d ' ')"
    [ ${#code} = 4 ] || return 0
    line="$(grep -E "^ +[0-9a-f|]{40,}\) game=.*cart=\"${code:0:3}E [0-9]\"" "${BASH_SOURCE[0]}" | head -1)" || return 0
    name="$(sed 's/.*title="\([^"]*\)".*/\1/' <<<"$line")"
    need="$(sed 's/.*cart="[^ ]* \([0-9]\)".*/\1/' <<<"$line")"
    case "${code:3}" in
    E) country="US" ;; J) country="Japanese" ;; D) country="German" ;; F) country="French" ;;
    U) country="Australian" ;; *) country="European" ;;
    esac
    if [ "$country" != US ] || [ "$rev" != "$need" ]; then
        why="this is the $country version 1.$rev of $name; the port needs the US version 1.$need"
    else
        why="this is $name in the right version (US 1.$rev), but a changed copy (a hack, a translation, a trainer or a bad dump); the port needs an unchanged one"
    fi
    why="$why (sha1 $(sed 's/^ *\([0-9a-f]*\).*/\1/' <<<"$line"))"
}

# unzip_roms <zip>: takes the ROMs in it out into roms/ and prints their paths.
unzip_roms() {
    mkdir -p "$root/roms"
    python3 -I - "$1" "$root/roms" <<'PY'
import os, shutil, sys, zipfile
try:
    with zipfile.ZipFile(sys.argv[1]) as z:
        for m in z.infolist():
            name = os.path.basename(m.filename.replace("\\", "/"))
            if m.is_dir() or not name.lower().endswith((".z64", ".v64", ".n64")) or m.file_size > 64 << 20:
                continue
            out = os.path.join(sys.argv[2], name)
            with z.open(m) as src, open(out, "wb") as dst:
                shutil.copyfileobj(src, dst)
            print(out)
except (zipfile.BadZipFile, NotImplementedError, RuntimeError) as e:
    print(f"  {sys.argv[1]}: {e}", file=sys.stderr)
PY
}

# to_z64 <ROM>: the path of a big-endian (.z64) copy: the ROM itself, or one
# converted from .v64 (16-bit swapped) or .n64 (32-bit swapped) into roms/.
to_z64() {
    local magic out
    magic="$(head -c4 "$1" | od -An -tx1 | tr -d ' \n')"
    case "$magic" in
    80371240) printf '%s\n' "$1" ;;
    37804012|40123780)
        mkdir -p "$root/roms"
        out="$root/roms/$(basename -- "${1%.*}").z64"
        python3 - "$1" "$out" "$magic" <<'PY'
import sys
src = open(sys.argv[1], "rb").read()
w = 2 if sys.argv[3] == "37804012" else 4
d = bytearray(len(src))
for i in range(w):  # reverse each 2- or 4-byte group
    d[i::w] = src[w - 1 - i::w]
open(sys.argv[2], "wb").write(d)
PY
        printf '%s\n' "$out" ;;
    *) return 1 ;;
    esac
}

# --- every ROM given: build each game, then assemble sd-card/ ---------------
if [ "${1:-}" != --one ]; then
    [ $# -gt 0 ] || { echo "usage: $0 <ROM or folder of ROMs> [...]"; exit 1; }
    files=() roms=()
    for a in "$@"; do
        if [ -d "$a" ]; then
            while IFS= read -r -d '' f; do files+=("$f"); done < <(find -L "$a" -maxdepth 1 -type f \
                \( -iname '*.z64' -o -iname '*.v64' -o -iname '*.n64' -o -iname '*.zip' \) -print0 | sort -z)
        elif [ -f "$a" ]; then files+=("$a")
        else echo "not found: $a"; exit 1
        fi
    done
    for f in "${files[@]}"; do
        case "$f" in
        *.[zZ][iI][pP]) while IFS= read -r z; do roms+=("$z"); done < <(unzip_roms "$f") ;;
        *) roms+=("$f") ;;
        esac
    done
    [ ${#roms[@]} -gt 0 ] || { echo "no ROMs (.z64, .v64, .n64, or a .zip with one) found in: $*"; exit 1; }

    declare -A rom_of=()
    games=() skipped=()
    for f in "${roms[@]}"; do
        if ! z="$(to_z64 "$f")"; then skipped+=("$(basename -- "$f"): not an N64 ROM"); continue; fi
        if ! identify "$(sha1sum "$z" | cut -d' ' -f1)"; then explain "$z"; skipped+=("$(basename -- "$f"): $why"); continue; fi
        if [ -n "${rom_of[$game]:-}" ]; then skipped+=("$(basename -- "$f"): $title again"); continue; fi
        rom_of[$game]="$z"; games+=("$game")
    done
    say "Found ${#games[@]} supported game(s): ${games[*]:-none}"
    for s in "${skipped[@]}"; do echo "  skipped $s"; done
    [ ${#games[@]} -gt 0 ] || exit 1

    logs="${N64WII_LOGS:-$root/logs}"
    mkdir -p "$logs"
    built=() failed=()
    for g in "${games[@]}"; do
        if { echo "n64toWii build $(cat "$root/wii/version.txt"), $g, $(date '+%Y-%m-%d %H:%M')"
             "$root/setup.sh" --one "${rom_of[$g]}"; } 2>&1 | tee "$logs/setup-$g.log" &&
            [ -f "$root/wii/$g/dist/n64wii/$g/boot.dol" ]; then built+=("$g")
        else failed+=("$g")
        fi
    done

    # sd-card/ (or $N64WII_SD) is made afresh each time; a folder this script
    # did not make is never cleared.
    sd="${N64WII_SD:-$root/sd-card}"
    if [ ${#built[@]} -gt 0 ]; then
        if [ -d "$sd" ] && [ -n "$(ls -A "$sd")" ] && [ ! -f "$sd/.n64towii" ]; then
            echo "$sd is not empty and was not made by this script: not touching it"; exit 1
        fi
        rm -rf "$sd" && mkdir -p "$sd" && touch "$sd/.n64towii"
        cp -r "$root/wii/launcher/dist/." "$sd/"
        for g in "${built[@]}"; do
            cp -r "$root/wii/$g/dist/." "$sd/"
            cp "${rom_of[$g]}" "$sd/n64wii/$g/$g.z64"
        done
    fi

    say "Done"
    [ ${#built[@]} -eq 0 ] || echo "Built: ${built[*]}"
    if [ ${#failed[@]} -gt 0 ]; then
        echo "Failed: ${failed[*]}"
        for g in "${failed[@]}"; do
            echo
            echo "The end of $logs/setup-$g.log:"
            tail -n 15 "$logs/setup-$g.log" | cut -c1-300 | sed 's/^/    /'
        done
        echo
        echo "Running this again goes on where it stopped (a download that timed out is"
        echo "the usual reason). If it fails again, please send that whole file with an"
        echo "issue on the project's GitHub page."
    fi
    for s in "${skipped[@]}"; do echo "Skipped $s"; done
    [ ${#built[@]} -eq 0 ] || cat <<EOF

Copy everything in $sd/ to the root of your SD card (your ROMs are
included, so keep the card to yourself). Start "n64toWii" from the Homebrew
Channel and pick a game.
EOF
    [ ${#failed[@]} -eq 0 ]
    exit
fi

# --- one game (setup.sh --one <big-endian ROM>) ------------------------------
rom="$2"
identify "$(sha1sum "$rom" | cut -d' ' -f1)" || { echo "$rom: $why"; exit 1; }
say "Setting up $title"

# --- MIPS binutils (to build the decompilation) -----------------------------
if ! command -v mips-linux-gnu-as >/dev/null && [ ! -x "$root/toolchain/mips/usr/bin/mips-linux-gnu-as" ]; then
    say "Unpacking MIPS binutils into toolchain/mips"
    mkdir -p "$root/toolchain/debs"
    (cd "$root/toolchain/debs" && apt download binutils-mips-linux-gnu)
    dpkg -x "$root"/toolchain/debs/binutils-mips-linux-gnu_*.deb "$root/toolchain/mips"
fi

# --- devkitPPC + libogc (to build for Wii) ----------------------------------
if [ ! -x "$root/toolchain/devkitpro/devkitPPC/bin/powerpc-eabi-gcc" ]; then
    say "Fetching devkitPPC + libogc into toolchain/devkitpro (about 1 GB)"
    python3 "$root/toolchain/fetch-devkitppc.py"
fi

# shellcheck disable=SC1091
source "$root/toolchain/env.sh"

if [ ! -x "$root/.venv/bin/python" ] || [ -f "$root/.venv-unfinished" ]; then
    say "Creating the Python environment"
    : >"$root/.venv-unfinished"
    python3 -m venv "$root/.venv"
    "$root/.venv/bin/pip" install -q -r "$root/wii/hm64/requirements-decomp.txt"
    rm -f "$root/.venv-unfinished"
fi
py="$root/.venv/bin/python"

fetch_kmc_gcc() { # <dir>: the original compiler (KMC GCC 2.7.2) for Harvest Moon 64
    if [ ! -x "$1/gcc" ]; then
        say "Fetching the original compiler (KMC GCC 2.7.2) for the decompilation"
        mkdir -p "$1"
        wget -q -O - "https://github.com/decompals/mips-gcc-2.7.2/releases/download/main/gcc-2.7.2-linux.tar.gz" | tar -xz -C "$1"
        wget -q -O - "https://github.com/decompals/mips-binutils-2.6/releases/latest/download/binutils-2.6-linux.tar.gz" | tar -xz -C "$1"
        chmod -R +x "$1"
    fi
}

# clone_at <url> <folder> <commit> [submodule arguments]: a repository at that
# commit, complete or not there at all: an interrupted download is started
# afresh the next time instead of being taken for a finished one.
clone_at() {
    local url="$1" to="$2" commit="$3"
    shift 3
    rm -rf "$to.part"
    git clone "$url" "$to.part"
    git -C "$to.part" checkout -q -B wii-port "$commit"
    [ $# = 0 ] || git -C "$to.part" submodule update -q --init "$@"
    mv "$to.part" "$to"
}

# decomp <url> <commit> [submodule arguments]: $d as the decompilation at that
# commit with this version's Wii patch (source fixes guarded by TARGET_WII; the
# N64 build is unchanged). The patch in place is kept in
# .git/n64towii.patch, so that an update can take it out and put the new one in
# (until 2026-12-29 only the first run applied it).
decomp() {
    local patch="$root/wii/$game/decomp-wii.patch" have="$d/.git/n64towii.patch" f
    if [ -d "$d/.git" ] && [ ! -f "$have" ] && ! git -C "$d" rev-parse -q --verify wii-port >/dev/null 2>&1; then
        say "The decompilation's download was not finished: starting it again"
        rm -rf "$d"
    fi
    if [ ! -d "$d/.git" ]; then
        say "Cloning the decompilation"
        clone_at "$1" "$d" "$2" "${@:3}"
        : >"$have"
    fi
    [ -f "$patch" ] || patch=/dev/null
    if [ ! -f "$have" ]; then
        # Made before the patch was recorded. Its submodules may be missing,
        # and which patch it has is not known: is it this one?
        [ $# -le 2 ] || git -C "$d" submodule update -q --init "${@:3}"
        if [ ! -s "$patch" ] || git -C "$d" apply -R --check "$patch" 2>/dev/null; then
            cp "$patch" "$have"
        else
            say "Bringing the decompilation's Wii patch up to date"
            git -C "$d" diff >"$d/.git/n64towii-before.patch"
            { git -C "$d" diff --name-only | while IFS= read -r f; do ! grep -q TARGET_WII "$d/$f" 2>/dev/null || echo "$f"; done
              sed -n 's|^+++ b/||p' "$patch"; } | sort -u | while IFS= read -r f; do
                if git -C "$d" cat-file -e "HEAD:$f" 2>/dev/null; then git -C "$d" checkout -q HEAD -- "$f"; else rm -f "$d/$f"; fi
            done
            git -C "$d" apply "$patch"
            cp "$patch" "$have"
        fi
    elif ! cmp -s "$patch" "$have"; then
        [ ! -s "$have" ] || { say "Bringing the decompilation's Wii patch up to date"; git -C "$d" apply -R "$have"; }
        : >"$have"
        [ ! -s "$patch" ] || git -C "$d" apply "$patch"
        cp "$patch" "$have"
    fi
}

fetch_ultralib() { # libultra's own headers and sources (decompals/ultralib) for the runtime
    if [ ! -d "$root/toolchain/ultralib/.git" ]; then
        say "Fetching the libultra headers into toolchain/ultralib"
        clone_at https://github.com/decompals/ultralib.git "$root/toolchain/ultralib" 46d44576156a83fc16a8196d7b5141e43a7b149d
    fi
}

fetch_ultralib

case "$game" in
hm64)
    d="$root/hm64-decomp"
    decomp https://github.com/harvestwhisperer/hm64-decomp.git 9824b8810fe97c3cf4d37ec887e02f968c6462fb
    fetch_kmc_gcc "$d/tools/gcc-2.7.2"
    [ -x "$d/tools/build/mkldscript" ] || (cd "$d" && gcc -o tools/build/mkldscript tools/build/mkldscript.c tools/build/spec.c tools/build/util.c)
    if [ ! -f "$d/hm64.elf" ]; then
        say "Building the decompilation from your ROM (several minutes)"
        cp "$rom" "$d/baserom.us.z64"
        (cd "$d" && make setup PYTHON="$py" && make -j"$(nproc)" PYTHON="$py")
    fi
    ;;
sk2)
    d="$root/sk2-decomp"
    decomp https://github.com/cdlewis/snowboardkids2-decomp.git 15bbeac7a2a6472aaff25e6536c70c5f15105165 \
        lib/ultralib lib/libmus lib/f3dex2
    [ -x "$d/tools/gcc_kmc/gcc" ] || { say "Fetching the original compiler for the decompilation"; make -C "$d/tools"; }
    if [ ! -f "$d/build/snowboardkids2.elf" ]; then
        say "Building the decompilation from your ROM (several minutes)"
        cp "$rom" "$d/snowboardkids2.z64"
        # CC_CHECK: the decomp's optional clang lint step, not needed here.
        (cd "$d" && PATH="$root/.venv/bin:$PATH" make extract PYTHON=python &&
            PATH="$root/.venv/bin:$PATH" make -j"$(nproc)" PYTHON=python CC_CHECK="$root/wii/sk2/nocheck.sh")
    fi
    ;;
sk1)
    d="$root/sk1-decomp"
    # Only the submodule the build uses (the others are developer tools).
    decomp https://github.com/cdlewis/snowboardkids-decomp.git 4422af6802b8120b9df5969943689fc694cecc57 \
        tools/asm-processor
    # clang, for the few data files IDO cannot compile: the system's, or one
    # unpacked into toolchain/clang like the MIPS binutils (no root needed).
    # (clang 14 rejects the decomp's flags: "ABI 'o32' is not supported on CPU 'mips3'".)
    if ! command -v clang >/dev/null || [ "$(clang -dumpversion | cut -d. -f1)" -lt 18 ]; then
        if [ ! -x "$root/toolchain/clang/usr/lib/llvm-18/bin/clang" ]; then
            say "Unpacking clang into toolchain/clang"
            mkdir -p "$root/toolchain/debs/clang"
            (cd "$root/toolchain/debs/clang" && apt download clang-18 libclang-cpp18 libllvm18 libclang-common-18-dev)
            for deb in "$root"/toolchain/debs/clang/*.deb; do dpkg -x "$deb" "$root/toolchain/clang"; done
        fi
        export PATH="$root/toolchain/clang/usr/lib/llvm-18/bin:$PATH"
    fi
    # The original compiler (IDO 5.3, static recompilation).
    [ -x "$d/tools/ido-recomp/linux/cc" ] || { say "Fetching the original compiler for the decompilation"; make -C "$d/tools"; }
    # Its own Python environment: it pins its own fork of splat.
    if [ ! -x "$d/.venv/bin/python" ]; then
        python3 -m venv "$d/.venv"
        "$d/.venv/bin/pip" install -q -r "$d/requirements-build.txt"
    fi
    if [ ! -f "$d/build/snowboardkids.elf" ]; then
        say "Building the decompilation from your ROM (several minutes)"
        cp "$rom" "$d/snowboardkids.z64"
        # CC_CHECK: clang, for the few data files IDO cannot compile (its lint
        # step on every file is skipped). The build ends by checking the
        # rebuilt ROM against snowboardkids.sha1.
        (cd "$d" && PATH="$d/.venv/bin:$PATH" make VERSION=us extract PYTHON=python &&
            PATH="$d/.venv/bin:$PATH" make -j"$(nproc)" VERSION=us PYTHON=python CC_CHECK="$root/wii/sk1/cc_check.sh")
    fi
    ;;
pw64)
    d="$root/pw64-decomp"
    decomp https://github.com/n64decomp/pw64.git 72ba33bd6b008cdd13c7e02e6aba5862ffb91867 --recursive
    if [ ! -x "$d/.venv/bin/python" ]; then
        python3 -m venv "$d/.venv"
    fi
    if [ ! -f "$d/build/pilotwings64.us.elf" ]; then
        say "Building the decompilation from your ROM (several minutes)"
        cp "$rom" "$d/baserom.us.z64"
        # The build ends by checking the rebuilt ROM ("pilotwings64.us.z64: OK").
        (cd "$d" && make dependencies PYTHON="$d/.venv/bin/python" &&
            PATH="$d/.venv/bin:$PATH" make init PYTHON="$d/.venv/bin/python")
    fi
    ;;
dkr)
    d="$root/dkr-decomp"
    decomp https://github.com/DavidSM64/Diddy-Kong-Racing.git a5eb080fa8f91b97d6f6495e0549ef7121ae7496 \
        --recursive
    # Its asset tool needs the PCRE2 headers: the system's, or the Debian
    # package unpacked into toolchain/pcre2 (no root needed).
    pcre="$root/toolchain/pcre2/usr"
    if ! echo '#include <pcre2.h>' | cpp -DPCRE2_CODE_UNIT_WIDTH=8 >/dev/null 2>&1 && [ ! -f "$pcre/include/pcre2.h" ]; then
        say "Unpacking the PCRE2 headers into toolchain/pcre2"
        mkdir -p "$root/toolchain/debs/pcre2"
        (cd "$root/toolchain/debs/pcre2" && apt download libpcre2-dev)
        dpkg -x "$root"/toolchain/debs/pcre2/libpcre2-dev_*.deb "$root/toolchain/pcre2"
        ln -sf /usr/lib/x86_64-linux-gnu/libpcre2-8.so.0 "$pcre/lib/x86_64-linux-gnu/libpcre2-8.so"
    fi
    # libultra's own headers (decompals/ultralib): the runtime is compiled
    # against F3DEX2's command numbers, which the game's gbi.h lacks.
    if [ ! -f "$d/build/dkr.us.v80.z64" ]; then
        say "Building the decompilation from your ROM (several minutes)"
        cp "$rom" "$d/baseroms/"
        # setup: its Python environment, the original compiler (IDO) and its
        # tools; the build ends by checking the rebuilt ROM's SHA1.
        (cd "$d" && CPATH="$pcre/include" LIBRARY_PATH="$pcre/lib/x86_64-linux-gnu" make setup &&
            make extract REGION=us VERSION=v80 && make -j"$(nproc)" REGION=us VERSION=v80)
    fi
    ;;
pd)
    d="$root/pd-decomp"
    decomp https://github.com/n64decomp/perfect_dark.git 169ed48bdcbfb3b568b028bd5bebb27680073514
    # The original compilers, IDO 5.3 and 7.1, by static recompilation. (The
    # decomp's own recipe needs libcapstone; this newer recompiler does not.)
    recomp="$root/toolchain/ido-static-recomp"
    if [ ! -x "$recomp/build/7.1/out/cc" ]; then
        say "Building the original compilers (IDO 5.3 and 7.1) into toolchain/ido-static-recomp"
        [ -d "$recomp/.git" ] || git clone -q https://github.com/decompals/ido-static-recomp.git "$recomp"
        git -C "$recomp" checkout -q d5aec59932034b8a20f23f471297a55c45dcbc45
        make -C "$recomp" setup -j"$(nproc)"   # its disassembler library, then the recompiler
        make -C "$recomp" VERSION=5.3 RELEASE=1 -j"$(nproc)"
        make -C "$recomp" VERSION=7.1 RELEASE=1 -j"$(nproc)"
    fi
    mkdir -p "$d/build/recomp/5.3" "$d/build/recomp/7.1" "$d/tools/recomp"
    cp "$recomp"/build/5.3/out/* "$d/build/recomp/5.3/"
    cp "$recomp"/build/7.1/out/* "$d/build/recomp/7.1/"
    # The decomp's Makefile would rebuild them from its own (empty) submodule.
    touch -d 2000-01-01 "$d/tools/recomp/recomp.cpp"
    touch -d 2000-01-02 "$d/build/recomp/recomp"
    touch "$d"/build/recomp/5.3/* "$d"/build/recomp/7.1/*
    # armips, for the microcode sources: compiled with g++ (no cmake needed).
    if [ ! -x "$root/toolchain/armips/armips" ]; then
        say "Building armips into toolchain/armips"
        [ -d "$root/toolchain/armips-src/.git" ] ||
            git clone -q https://github.com/Kingcom/armips.git "$root/toolchain/armips-src"
        git -C "$root/toolchain/armips-src" checkout -q 62adab4ef30da765f5cf22a451eb08a59c54dc8b
        mkdir -p "$root/toolchain/armips"
        (cd "$root/toolchain/armips-src" &&
            g++ -std=c++17 -O1 -DARMIPS_USE_STD_FILESYSTEM -I. -Iext/tinyformat \
                $(find Archs Commands Core Parser Util Main -name '*.cpp') -o "$root/toolchain/armips/armips")
    fi
    # libultra's own headers (decompals/ultralib) for the runtime.
    if [ ! -f "$d/build/ntsc-final/pd.z64" ]; then
        say "Building the decompilation from your ROM (several minutes)"
        cp "$rom" "$d/pd.ntsc-final.z64"
        # The rebuilt ROM is checked against yours afterwards.
        (cd "$d" && export PATH="$root/toolchain/armips:$PATH" && make extract && make -j"$(nproc)")
        [ "$(md5sum < "$d/build/ntsc-final/pd.z64")" = "$(md5sum < "$rom")" ] ||
            { echo "The decompilation's ROM does not match yours."; exit 1; }
    fi
    ;;
bt1)
    d="$root/bt1-decomp"
    decomp https://github.com/TheGh0stShip/BattleTanx.git 093a4fd0734133e64a19a282ab6632e1200bfffb
    # Not built: it has no linked program (wii/bt1/NOTES.md). The Wii build
    # reads its sources and checks their data against your ROM.
    export ROM="$rom"
    ;;
bt2)
    d="$root/bt2-decomp"
    decomp https://github.com/TheGh0stShip/BattleTanx-Global-Assault.git a743d7bdf068e68d1c00136456448a5172987071
    # Not built, as for BattleTanx (wii/bt1/NOTES.md).
    export ROM="$rom"
    ;;
bk)
    d="$root/bk-decomp"
    decomp https://gitlab.com/banjo.decomp/banjo-kazooie.git 7b6a4c44a1a5bf80977adcf48d822ea9d6bdf899 \
        --recursive
    if [ ! -f "$d/build/us.v10/banjo.us.v10.z64" ]; then
        # Its ROM tools (bk_rom_compressor, bk_asset_tool) are Rust programs.
        # It assembles with the MIPS gcc: the system's, or gcc 12 unpacked
        # into toolchain/mips next to the binutils.
        if ! command -v mips-linux-gnu-gcc >/dev/null; then
            if [ ! -x "$root/toolchain/mips/usr/bin/mips-linux-gnu-gcc" ]; then
                say "Unpacking the MIPS gcc into toolchain/mips"
                mkdir -p "$root/toolchain/debs/mipsgcc"
                (cd "$root/toolchain/debs/mipsgcc" &&
                    apt download gcc-12-mips-linux-gnu cpp-12-mips-linux-gnu gcc-12-mips-linux-gnu-base)
                for deb in "$root"/toolchain/debs/mipsgcc/*.deb; do dpkg -x "$deb" "$root/toolchain/mips"; done
                ln -sf mips-linux-gnu-gcc-12 "$root/toolchain/mips/usr/bin/mips-linux-gnu-gcc"
            fi
        fi
        command -v cargo >/dev/null || [ -x "$HOME/.cargo/bin/cargo" ] ||
            { echo "Banjo-Kazooie's decompilation needs Rust (cargo): see https://rustup.rs"; exit 1; }
        export PATH="$HOME/.cargo/bin:$PATH"
        say "Building the decompilation from your ROM (several minutes)"
        cp "$rom" "$d/baserom.us.v10.z64"
        [ -d "$d/.venv" ] || { python3 -m venv "$d/.venv" && "$d/.venv/bin/python3" -m pip install -q -r "$d/requirements.txt"; }
        # Its own build fetches the original compiler (IDO 5.3, statically
        # recompiled) and checks the rebuilt ROM against yours.
        (cd "$d" && . .venv/bin/activate && make -j"$(nproc)")
    fi
    ;;
gga)
    d="$root/gga-decomp"
    decomp https://github.com/PandaPandel/Goemons-Great-Adventure-Decomp.git cd9fc66 --recursive
    if [ ! -f "$d/build/goemonsgreatadv.us.z64" ]; then
        say "Building the decompilation from your ROM (about 5 minutes)"
        cp "$rom" "$d/baserom.us.z64"
        # Its build looks for mips64-elf binutils; Ubuntu's mips-linux-gnu
        # ones name two bare-metal targets differently (wii/gga/NOTES.md).
        mips="$(command -v mips-linux-gnu-as >/dev/null && dirname "$(command -v mips-linux-gnu-as)" || echo "$root/toolchain/mips/usr/bin")"
        mkdir -p "$d/tools/mips64/bin"
        for tool in as ar nm objdump; do
            ln -sf "$mips/mips-linux-gnu-$tool" "$d/tools/mips64/bin/mips64-elf-$tool"
        done
        for t in ld:elf32ebmip:elf32btsmip objcopy:elf32-bigmips:elf32-tradbigmips; do
            IFS=: read -r tool from to <<<"$t"
            printf '#!/bin/sh\nfor a in "$@"; do [ "$a" = %s ] && a=%s; set -- "$@" "$a"; shift; done\nexec %s "$@"\n' \
                "$from" "$to" "$mips/mips-linux-gnu-$tool" >"$d/tools/mips64/bin/mips64-elf-$tool"
            chmod +x "$d/tools/mips64/bin/mips64-elf-$tool"
        done
        [ -d "$d/.venv" ] || { python3 -m venv "$d/.venv" && "$d/.venv/bin/python" -m pip install -q -r "$d/requirements.txt"; }
        # Setup fetches the original compilers (IDO 5.3 and 7.1, statically
        # recompiled); the build prints MATCH for both checksums.
        (cd "$d" && .venv/bin/python canon-decompilation-tools/build_rom.py --setup &&
            .venv/bin/python canon-decompilation-tools/build_rom.py)
        [ "$(md5sum < "$d/build/goemonsgreatadv.us.z64")" = "$(md5sum < "$rom")" ] ||
            { echo "The decompilation's ROM does not match yours."; exit 1; }
    fi
    ;;
thps)
    d="$root/thps-decomp"
    decomp https://github.com/andrewnakas/thps64.git 82558fda15dec4ee3cf2549dab188e3342b6ed32
    # Not built, as for BattleTanx (wii/thps/NOTES.md): the Wii build reads
    # its sources and unpacks the game image from your ROM at start.
    ;;
turok2)
    d="$root/turok2-decomp"
    decomp https://github.com/mgrz18/turok2-decomp.git 0e1900014c87d24ef12cdf73710d08ae304ae7ea lib/ultralib
    # Not built: its matching build needs SN64's compiler, which is not free.
    # The Wii build compiles its sources and takes the data from your ROM at
    # start, at the addresses its link layout gives (wii/turok2/NOTES.md).
    ;;
ddgq)
    d="$root/ddgq-decomp"
    decomp https://github.com/TK22-26/donald-duck-goin-quackers-decomp.git e19453cbd37116a9a71b880283216193ed743018
    if [ ! -f "$d/build/matching/cpu/program.elf" ]; then
        say "Building the decompilation (a minute or two)"
        # Its program only, which needs no ROM (its own "setup" also builds
        # an assembler for the graphics chip's code, not used here). The Wii
        # build takes names and addresses from the ELF this leaves
        # (wii/ddgq/NOTES.md).
        (cd "$d" && PYTHONPATH=matching "$py" -c 'import compiler; compiler.tools(install=True)' &&
            "$py" matching/build.py cpu --require-complete -j"$(nproc)")
    fi
    ;;
scooby)
    d="$root/scooby-decomp"
    decomp https://github.com/TK22-26/Caper64.git 246f3c1d8f94d1aee6c0712bb8a3f283b6f63526
    if [ ! -f "$d/build/matching/us1.1/cpu/cpu.elf" ]; then
        say "Building the decompilation (a minute)"
        # Its program only, which needs no ROM. The Wii build takes names and
        # addresses from the ELF this leaves (wii/scooby/NOTES.md).
        (cd "$d" && "$py" matching/build.py setup && "$py" matching/build.py cpu --revision 1.1 -j"$(nproc)")
    fi
    ;;
jeopardy)
    d="$root/jeopardy-decomp"
    decomp https://github.com/TheGh0stShip/Jeopardy-N64.git b6c1b19bb74664de0814e154c18f09f95d82ea2d
    # Not built: the Wii build compiles its sources and takes the game's data
    # from your ROM at start, at its N64 addresses (wii/jeopardy/NOTES.md).
    export ROM="$rom"
    ;;
wof)
    d="$root/wof-decomp"
    decomp https://github.com/TheGh0stShip/Wheel-of-Fortune-N64.git f5f71c2524d6b2f9a7457a783a0e0bf3cc9683a8
    # Not built: the Wii build compiles its sources and takes the game's data
    # from your ROM at start, at its N64 addresses (wii/wof/NOTES.md).
    export ROM="$rom"
    ;;
rugrats)
    d="$root/rugrats-decomp"
    decomp https://github.com/TheGh0stShip/Rugrats-Scavenger-Hunt.git 970beb763697053eded0513de0a05a55a9cfb2b0
    # Not built: the Wii build compiles its sources and takes the game's data
    # from your ROM at start, at its N64 addresses (wii/rugrats/NOTES.md).
    export ROM="$rom"
    ;;
elmola)
    d="$root/elmola-decomp"
    decomp https://github.com/TheGh0stShip/Sesame-Street-Elmos-Letter-Adventure-N64.git f61947f51c01eae0477c858982b6e6f74735b7ec
    # Not built: the Wii build compiles its sources and takes the game's data
    # from your ROM at start, at its N64 addresses (wii/elmola/NOTES.md).
    export ROM="$rom"
    ;;
elmonj)
    d="$root/elmonj-decomp"
    decomp https://github.com/TheGh0stShip/Sesame-Street-Elmos-Number-Journey-N64.git 2e24ee2917529cc5ef6b8c3853713a9f5ab27796
    # Not built: the Wii build compiles its sources and takes the game's data
    # from your ROM at start, at its N64 addresses (wii/elmonj/NOTES.md).
    export ROM="$rom"
    ;;
hwtr)
    d="$root/hwtr-decomp"
    decomp https://github.com/orymizak/hwtr-decomp.git e0a474042aaf9e7fbf3fc53fbf45c24f10e5f3dd
    if [ ! -f "$d/build/hotwheelsturbo.elf" ]; then
        say "Building the decompilation from your ROM (a few minutes)"
        cp "$rom" "$d/baserom.z64"
        [ -d "$d/.venv" ] || { python3 -m venv "$d/.venv" && "$d/.venv/bin/python" -m pip install -q -r "$d/requirements.txt"; }
        # Its toolchain target fetches the original compiler (KMC GCC 2.7.2)
        # and libultra's headers; the build prints OK when the rebuilt ROM
        # matches yours. The Wii build reads the names and addresses from
        # the ELF it leaves (wii/hwtr/NOTES.md).
        (cd "$d" && make toolchain && PYTHON="$d/.venv/bin/python" make split &&
            PYTHON="$d/.venv/bin/python" make -j"$(nproc)")
    fi
    ;;
hh)
    d="$root/hh-decomp"
    # The patch also adds src/asm_sdk/rspboot.s, which the decomp's
    # libultra list names but its repository lacks (wii/hh/NOTES.md).
    decomp https://github.com/southcitycapture/hybridheaven-decomp.git 5538c992a9d516f720e166720b9c81d93b74d231
    if [ ! -f "$d/build/hybridheaven.elf" ]; then
        say "Building the decompilation from your ROM (a few minutes)"
        mkdir -p "$d/baserom"
        cp "$rom" "$d/baserom/baserom.us.z64"
        # Its setup fetches the original compilers (IDO, recompiled) and
        # libultra's source; the build prints OK when the rebuilt ROM
        # matches yours. The Wii build reads the names and addresses from
        # the ELF it leaves (wii/hh/NOTES.md).
        (cd "$d" && tools/setup.sh && . ./env.sh && make setup && make -j"$(nproc)")
    fi
    ;;
esac

# --- the Wii build -----------------------------------------------------------
if [ ! -f "$root/wii/$game/Makefile" ]; then
    say "The decompilation of $title is built; its Wii build does not exist yet"
    exit 0
fi
say "Building the Wii program"
make -C "$root/wii/$game" package

# --- the launcher (the Homebrew Channel entry that starts every port) -------
say "Building the launcher"
make -C "$root/wii/launcher" package
