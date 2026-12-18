#!/usr/bin/env python3
"""List the decomp's assembly rewrites that change more than layout.

The Rugrats decomp builds some units by compiling the C and then rewriting
the assembly until it matches the ROM (tools/normalize_sn_schedule.py and
tools/normalize_kmc_schedule.py: replace_once(text, old, new, why)). Most
rewrites only reorder instructions or pick other registers, but a rewrite
can also change what the code does (func_8001D91C's and func_800327A0's
`beq` became `bne`), and then the C the port compiles is not what the N64
ran. This prints each rewrite whose instructions differ beyond order:
another branch, compare, constant or load offset. Each one listed needs
reading against the ROM (NOTES.md).

Usage: normalize_audit.py [decomp dir]   (default: ../../rugrats-decomp)
"""
import ast
import collections
import os
import re
import sys

SKIP = {"nop", "j", "b", "move", "jal"}


def instructions(text):
    out = []
    for line in text.split("\n"):
        line = line.strip()
        if not line or line.startswith(".") or line.endswith(":") or line.startswith("#"):
            continue
        out.append(re.sub(r"\s*#.*", "", line))
    return out


def opcode(ins):
    return re.split(r"[\t ,]+", ins)[0]


def signature(ins):
    """The opcode and its constants and offsets, without registers; None for
    jumps and moves (layout)."""
    parts = re.split(r"[\t ,]+", re.sub(r"\(\$\w+\)", "", ins))
    op = parts[0]
    if op in SKIP or op.startswith("b"):
        return None
    return (op, tuple(p for p in parts[1:] if p and not p.startswith("$")), ())


def is_test(op):
    return op.startswith("b") or op.startswith("slt") or op == "xori"


def rewrites(path):
    tree = ast.parse(open(path).read())
    for fn in [n for n in tree.body if isinstance(n, ast.FunctionDef)]:
        for call in ast.walk(fn):
            if not isinstance(call, ast.Call):
                continue
            name = call.func.attr if isinstance(call.func, ast.Attribute) else getattr(call.func, "id", "")
            if name == "replace_once" and len(call.args) >= 3:
                old, new = call.args[1], call.args[2]
            elif name == "replace" and len(call.args) >= 2:
                old, new = call.args[0], call.args[1]
            else:
                continue
            if isinstance(old, ast.Constant) and isinstance(new, ast.Constant) and isinstance(old.value, str):
                yield call.lineno, fn.name, old.value, new.value


def main():
    decomp = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "..", "rugrats-decomp")
    for tool in ("normalize_sn_schedule.py", "normalize_kmc_schedule.py"):
        path = os.path.join(decomp, "tools", tool)
        for line, fn, old, new in rewrites(path):
            a, b = instructions(old), instructions(new)
            if collections.Counter(a) == collections.Counter(b):
                continue
            ta = collections.Counter(o for o in map(opcode, a) if is_test(o))
            tb = collections.Counter(o for o in map(opcode, b) if is_test(o))
            sa = collections.Counter(filter(None, map(signature, a)))
            sb = collections.Counter(filter(None, map(signature, b)))
            if ta != tb or sa != sb:
                fmt = lambda c: " ".join(k if isinstance(k, str) else k[0] + " " + ",".join(k[1] + k[2])
                                         for k in c.elements())
                print(f"{tool}:{line} {fn}: -[{fmt((ta - tb) + (sa - sb))}] +[{fmt((tb - ta) + (sb - sa))}]")


if __name__ == "__main__":
    main()
