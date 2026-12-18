#!/usr/bin/env python3
"""Copy of a decomp C file without its MIPS register pins, for the Wii compiler.

Usage: unpin.py <in.c> <out.c>

Matching decomps pin locals to MIPS registers to reproduce the original
compiler's register allocation, and add empty asm statements as scheduling
barriers:

    register ListNode *next __asm__("$25") = node->next;
    __asm__("" : "=r"(next) : "0"(next));
    __asm__ volatile("" ::: "$2");

PowerPC GCC rejects the MIPS register names. Neither has a meaning off the
N64, so the copy drops the pin (the declaration stays a plain local), empty
asm statements that name MIPS registers, and MIPS `.set` directives. Empty
asm statements with only portable constraints stay (see barrier()). Any
other asm is left alone, so it still fails loudly.
Line numbers are kept (a statement that spans lines keeps its newlines).
"""
import re
import sys

# MIPS assembler directives at file scope (`__asm__(".set noreorder");`).
DIRECTIVE = re.compile(r'\b(?:__asm__|asm)\s*(?:volatile|__volatile__)?\s*\(\s*"\.set\s+\w+"\s*\)\s*;')
PIN = re.compile(r'\s*\b(?:__asm__|asm)\s*\(\s*"\$[^"]*"\s*\)')
BARRIER = re.compile(r'\b(?:__asm__|asm)\s*(?:volatile|__volatile__)?\s*\(\s*""[^;]*?\)\s*;')


# The constraint strings of an asm statement (after its empty template).
STRINGS = re.compile(r'"([^"]*)"')


def barrier(m):
    """An empty asm statement that only ties operands to registers
    (`__asm__("" : "=r"(q) : "0"(p))`) is kept: it is portable, and it may
    be an assignment in disguise (q = p: Rugrats' display-list macros and
    select_scene_texture_tiles, whose pointers were left unset when it was
    dropped). One naming MIPS registers ("$2") or constraints the PowerPC
    compiler does not have (hi/lo) is dropped."""
    text = m.group(0)
    constraints = STRINGS.findall(text)[1:]
    if all(re.fullmatch(r"[=+&rfmg0-9]*|memory", c) for c in constraints):
        return text
    return "\n" * text.count("\n")


def unpin(s):
    s = PIN.sub("", s)
    s = DIRECTIVE.sub("", s)
    return BARRIER.sub(barrier, s)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], encoding="utf-8", errors="surrogateescape") as f:
        s = f.read()
    with open(sys.argv[2], "w", encoding="utf-8", errors="surrogateescape") as f:
        f.write(f'#line 1 "{sys.argv[1]}"\n' + unpin(s))


if __name__ == "__main__":
    main()
