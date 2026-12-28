#!/usr/bin/env bash
# Finds code of a game that reaches past its own local variables: an array
# written past its end, a later argument read by stepping past an earlier
# one, a struct copied into a shorter one. On the N64 the neighbour was what
# the code meant (or nothing that mattered); on the Wii it is something else.
#
# Usage: wii/tools/bounds_check.sh <game> [game ...]
#   Compiles the game once more, in a folder of its own that is deleted
#   afterwards, with GCC's analyser (-fanalyzer) looking for out-of-bounds
#   accesses only. 2 to 6 minutes a game; low priority (nice).
#   Prints each place found and what it reads or writes. A place inside
#   something the analyser cannot follow (another function, an unknown index)
#   is not found.
#   "iteration N invokes undefined behavior": a loop past the declared end of
#   an array, in a game built without -fno-aggressive-loop-optimizations, so
#   GCC may take that end to be the loop's. Add the option (every game has it).
#   ALL=1: the findings about global variables too. Most are the decomp's
#   names for parts of one bigger variable, which the port keeps at their N64
#   addresses: harmless.
set -u
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/../.." && pwd)"
[ $# -ge 1 ] || { sed -n '2,/^set -u/{/^set -u/!p}' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 2; }
# shellcheck disable=SC1091
source "$root/toolchain/env.sh" >/dev/null 2>&1
gcc="$(command -v powerpc-eabi-gcc)" || { echo "no powerpc-eabi-gcc: toolchain/env.sh"; exit 2; }
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/bin"
off="$("$gcc" -Q --help=warnings -fanalyzer 2>/dev/null | grep -oE '^ *-Wanalyzer-[a-z-]+' |
    grep -v 'out-of-bounds\|too-complex\|symbol-too' | sed 's/ *-W/-Wno-/' | sort -u | tr '\n' ' ')"

# The compiler the Makefile finds: for each file it compiles, the real one
# with the analyser on. What it says goes to $BOUNDS_LOG; a file that takes
# over three minutes that way is compiled as usual (and listed).
cat >"$tmp/bin/powerpc-eabi-gcc" <<EOF
#!/usr/bin/env bash
args=() compile=0 out=/dev/null prev=
for x in "\$@"; do
    [ "\$x" = -w ] || args+=("\$x")
    [ "\$x" = -c ] && compile=1
    [ "\$prev" = -o ] && out="\$x"
    prev="\$x"
done
[ \$compile = 1 ] || exec "$gcc" "\$@"
in="\$(mktemp "$tmp/in.XXXXXX")"
first=() again=()
for x in "\${args[@]}"; do [ "\$x" = - ] && { cat >"\$in"; x="\$in"; }; first+=("\$x"); done
for x in "\$@"; do [ "\$x" = - ] && x="\$in"; again+=("\$x"); done
timeout 180 "$gcc" "\${first[@]}" -Wno-all -fanalyzer $off -Waggressive-loop-optimizations \\
    -fdiagnostics-plain-output 2>"\$in.txt"
r=\$?
[ \$r = 124 ] && echo "\$(basename "\$out"): not analysed (over 3 minutes)" >>"\$BOUNDS_LOG"
# (code piped in has no file name of its own: the object's)
name="\${out##*build/bounds/}"
grep -E 'aggressive-loop|out-of-bounds' "\$in.txt" |
    sed -E "s#^(<stdin>|\$in):#\${name%.o}:#" >>"\$BOUNDS_LOG"
[ \$r = 0 ] || { "$gcc" "\${again[@]}"; r=\$?; }
rm -f "\$in" "\$in.txt"
exit \$r
EOF
chmod +x "$tmp/bin/powerpc-eabi-gcc"

status=0
for game in "$@"; do
    dir="$root/wii/$game"
    [ -f "$dir/Makefile" ] || { echo "no such game: $game"; status=2; continue; }
    export BOUNDS_LOG="$tmp/$game.log"
    : >"$BOUNDS_LOG"
    (
        ulimit -v 4000000
        PATH="$tmp/bin:$PATH" nice -n 19 make -k -C "$dir" SHOTS=1 RT_CURRENT=1 BUILD=build/bounds \
            TARGET="$game-bounds" -j"${JOBS:-2}" "$game-bounds.elf" >"$tmp/$game.make" 2>&1
    )
    built=$?
    rm -rf "${dir:?}/build/bounds" "$dir/$game-bounds.elf" "$dir/$game-bounds.dol"
    python3 - "$BOUNDS_LOG" "$game" "${ALL:-0}" "$root" <<'PY'
import re
import sys

log, game, everything, root = sys.argv[1], sys.argv[2], sys.argv[3] == "1", sys.argv[4] + "/"
found, skipped, stack = {}, [], False
for line in open(log, errors="replace"):
    line = line.rstrip("\n").replace(root, "")
    if "not analysed" in line:
        skipped.append(line)
        continue
    m = re.match(r"(.*?):(\d+):\d+: (warning|note): (.*)", line)
    if not m:
        continue
    where, kind, text = f"{m[1]}:{m[2]}", m[3], m[4]
    if kind == "warning":
        stack = "stack-based" in text or "aggressive-loop" in text
        if stack or everything:
            found.setdefault(where, set())
            if "aggressive-loop" in text:
                found[where].add(re.sub(r" \[-W.*", "", text))
    elif where in found:
        found[where].add(re.sub(r"^\(\d+\) ", "", text))
print(f"{game}: {len(found)} to look at")
for where in sorted(found):
    print(f"  {where}")
    for text in sorted(found[where]):
        print(f"      {text}")
for line in skipped:
    print("  " + line)
PY
    [ $built = 0 ] || { echo "  $game did not build to the end:"; tail -4 "$tmp/$game.make" | cut -c1-200; status=1; }
done
exit $status
