#!/bin/sh
# Stand-in for the Snowboard Kids decomp's CC_CHECK (clang). The decomp runs
# clang two ways: as an optional lint (-fsyntax-only) on every C file, which
# is skipped here, and to compile a few data-only files to assembly (-S),
# which IDO cannot compile; those still need clang.
for a in "$@"; do
    [ "$a" = "-S" ] && exec clang "$@"
done
[ -p /dev/stdin ] && cat >/dev/null
exit 0
