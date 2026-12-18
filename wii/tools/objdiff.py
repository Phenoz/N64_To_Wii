#!/usr/bin/env python3
"""List the functions whose code differs between two builds of the same objects.

Usage: objdiff.py <dir A> <dir B> [objdump]

Each .o under dir A is paired with the same path under dir B (for example a
game's build/game and a build of it with one compiler flag changed). Prints
`<object> <function>` for every function whose instructions differ, then a
count. Addresses are left out of the comparison, so a function that only
moved does not count.
"""
import os
import re
import subprocess
import sys

FUNC = re.compile(r'^[0-9a-f]+ <(.+)>:$')
INSN = re.compile(r'^\s*[0-9a-f]+:\s*(.*)$')
TARGET = re.compile(r'\b[0-9a-f]+ (<[^>]+>)')


def functions(objdump, path):
    out = subprocess.run([objdump, '-d', '--no-show-raw-insn', path], capture_output=True, text=True).stdout
    funcs, name = {}, None
    for line in out.splitlines():
        m = FUNC.match(line)
        if m:
            name = m.group(1)
            funcs[name] = []
            continue
        m = INSN.match(line)
        if m and name:
            funcs[name].append(TARGET.sub(r'\1', m.group(1)).strip())
    return funcs


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    a_dir, b_dir = sys.argv[1], sys.argv[2]
    objdump = sys.argv[3] if len(sys.argv) == 4 else 'powerpc-eabi-objdump'
    changed = missing = 0
    for root, _, files in os.walk(a_dir):
        for f in sorted(files):
            if not f.endswith('.o'):
                continue
            a = os.path.join(root, f)
            rel = os.path.relpath(a, a_dir)
            b = os.path.join(b_dir, rel)
            if not os.path.exists(b):
                missing += 1
                continue
            fa, fb = functions(objdump, a), functions(objdump, b)
            for name in sorted(set(fa) | set(fb)):
                if fa.get(name) != fb.get(name):
                    print(rel, name)
                    changed += 1
    print(f'{changed} function(s) differ' + (f'; {missing} object(s) only in {a_dir}' if missing else ''))


if __name__ == '__main__':
    main()
