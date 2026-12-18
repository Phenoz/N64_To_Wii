#!/bin/sh
# Stand-in for the Snowboard Kids 2 decomp's optional "clang -fsyntax-only"
# lint step (CC_CHECK), so its build needs no clang. Reads and discards piped
# source; accepts any arguments; always succeeds.
[ -p /dev/stdin ] && cat >/dev/null
exit 0
