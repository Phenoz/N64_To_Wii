#!/usr/bin/env bash
# Finds code of a game that uses a local variable nothing has set. On the N64
# it got what lay in that place of the stack or in that register: often
# something the code counts on (three floats declared behind a matrix of 12
# numbers were its fourth row). On the Wii it is something else: 0 in the
# games built with -ftrivial-auto-var-init=zero, any number GCC likes in others.
#
# Usage: wii/tools/uninit_check.sh <game> [game ...]
#   Compiles the game once more, in a folder of its own that is deleted
#   afterwards, with GCC's warnings about such variables. 1 to 4 minutes a
#   game; low priority (nice). Prints each place and the variable.
#   Harmless are: variables of a struct copied whole, values passed on to a
#   function that ignores them, paddings.
#   MAYBE=1: also those that some ways through the function do not set (many;
#   most of these ways never happen).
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

# GCC says "is used uninitialized" of a use that is always reached, and "may be
# used" of all others: of those, the ones no line of the function sets.
cat >"$tmp/never.py" <<'EOF'
import re
import sys

name, source, said, everything = sys.argv[1:5]
text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m[0].count("\n"), open(source, errors="replace").read(), flags=re.S)
function = ""
for line in open(said, errors="replace"):
    m = re.search(r"In function '(\w+)'", line)
    if m:
        function = m[1]
    m = re.match(r"[^:]*:(\d+):\d+: warning: '?(.*?)'? (is|may be) used uninit", line)
    if not m:
        continue
    var = re.match(r"\w*", m[2])[0]
    if m[3] == "may be" and everything != "1":
        body = re.search(r"^[A-Za-z][^;{}]*\b" + function + r"\s*\([^;{}]*\)[^;{}]*\{.*?^\}", text, re.S | re.M)
        if not body or re.search(r"&\s*\(?" + var + r"\b|(\+\+|--)\s*" + var + r"\b|\b" + var +
                                 r"\b[^;=<>!&|(){},]*([-+*/|&^%]|<<|>>)?=(?!=)|\b" + var + r"\s*(\+\+|--)", body[0]):
            continue
    print(name, function, m[2], m[1], sep="\t")
EOF

# The compiler the Makefile finds: for each file it compiles, the real one with
# that warning on. What it says goes to $UNINIT_LOG.
cat >"$tmp/bin/powerpc-eabi-gcc" <<EOF
#!/usr/bin/env bash
args=() compile=0 out=/dev/null prev=
for x in "\$@"; do
    # (variables set to 0 by the compiler: no warning)
    case "\$x" in -w | -ftrivial-auto-var-init=*) ;; *) args+=("\$x") ;; esac
    [ "\$x" = -c ] && compile=1
    [ "\$prev" = -o ] && out="\$x"
    prev="\$x"
done
[ \$compile = 1 ] || exec "$gcc" "\$@"
in="\$(mktemp "$tmp/in.XXXXXX")"
first=() again=()
for x in "\${args[@]}"; do [ "\$x" = - ] && { cat >"\$in"; x="\$in"; }; first+=("\$x"); done
for x in "\$@"; do [ "\$x" = - ] && x="\$in"; again+=("\$x"); done
"$gcc" "\${first[@]}" -Wno-all -Wuninitialized -Wmaybe-uninitialized -fdiagnostics-plain-output 2>"\$in.txt"
r=\$?
# (code piped in has no file name of its own: the object's)
name="\${out##*build/uninit/}"
for x in "\${first[@]}"; do case "\$x" in *.c | *.i | *.cpp | "\$in") source="\$x" ;; esac; done
grep -q uninitialized "\$in.txt" &&
    python3 "$tmp/never.py" "\${name%.o}" "\$source" "\$in.txt" "${MAYBE:-0}" >>"\$UNINIT_LOG"
[ \$r = 0 ] || { "$gcc" "\${again[@]}"; r=\$?; }
rm -f "\$in" "\$in.txt"
exit \$r
EOF
chmod +x "$tmp/bin/powerpc-eabi-gcc"

status=0
for game in "$@"; do
    dir="$root/wii/$game"
    [ -f "$dir/Makefile" ] || { echo "no such game: $game"; status=2; continue; }
    export UNINIT_LOG="$tmp/$game.log"
    : >"$UNINIT_LOG"
    (
        ulimit -v 4000000
        PATH="$tmp/bin:$PATH" nice -n 19 make -k -C "$dir" SHOTS=1 RT_CURRENT=1 BUILD=build/uninit \
            TARGET="$game-uninit" -j"${JOBS:-2}" "$game-uninit.elf" >"$tmp/$game.make" 2>&1
    )
    built=$?
    rm -rf "${dir:?}/build/uninit" "$dir/$game-uninit.elf" "$dir/$game-uninit.dol"
    python3 - "$UNINIT_LOG" "$game" <<'PY'
import sys

found = {}
for line in open(sys.argv[1], errors="replace"):
    where, function, var, at = line.rstrip("\n").split("\t")
    found.setdefault((where, function), []).append(f"{var} (line {at})")
print(f"{sys.argv[2]}: {len(found)} functions to look at")
for (where, function), what in sorted(found.items()):
    print(f"  {where} {function}: {', '.join(what)}")
PY
    [ $built = 0 ] || { echo "  $game did not build to the end:"; tail -4 "$tmp/$game.make" | cut -c1-200; status=1; }
done
exit $status
