#!/usr/bin/env python3
"""What the original passed for the arguments a call leaves out.

    static_checks.py <game> | argregs.py <game> [--fixes <file>]
    argregs.py <game> --callers <function>
    argregs.py <game> --exit <function>

Reads static_checks.py's arg-count findings ("f declared () and called with
N argument(s); defined with M") and, for each call that passes fewer
arguments than the definition takes, finds the call (jal) in the original
build's disassembly and walks back from it to the last instruction that
wrote each missing argument register. That says what the N64 really passed:

  incoming aK    the caller's own K-th parameter, untouched since entry:
                 pass it on explicitly in the port
  <instruction>  a value set just before the call (often a leftover of an
                 earlier expression): pass the same value
  after call X   whatever X left in the register: undefined on N64 too,
                 so the callee must not depend on it (check what it does)

The walk is linear (it ignores branches): a branch target between the
write and the call is flagged "(branch target between)", look at those by
hand. Arguments past the fourth travel on the stack and are only listed.

--fixes <file> writes "<file>:<line> <function>: <arguments>" lines (Hybrid
Heaven's argfix.txt) for calls whose missing arguments are all the caller's
own parameters, untouched since entry; the rest as "# ... by hand" lines.
--callers <function> lists every call of the function in the original with
what a0-a3 hold there (for a caller decompiled with too few parameters).
--exit <function> says what a0-a3 hold when it returns (for "after call").
"""
import collections
import os
import re
import subprocess
import sys

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(os.path.dirname(here))
game = sys.argv[1]
gdir = os.path.join(root, "wii", game)
conf = dict(l.strip().split("=", 1) for l in open(os.path.join(gdir, "game.conf")) if "=" in l and not l.startswith("#"))
decomp = os.path.join(root, conf["decomp"])
elf = os.path.join(decomp, conf["n64_elf"])
objdump = os.path.join(root, "toolchain", "mips", "usr", "bin", "mips-linux-gnu-objdump")
env = dict(os.environ)
env["LD_LIBRARY_PATH"] = os.path.join(root, "toolchain", "mips", "usr", "lib", "x86_64-linux-gnu")

# function name -> [(addr, insn text)]
funcs = collections.defaultdict(list)
addrs = collections.defaultdict(set)
cur = None
out = subprocess.run([objdump, "-d", "--no-show-raw-insn", "-z", elf], capture_output=True, text=True, env=env).stdout
for line in out.splitlines():
    m = re.match(r"^([0-9a-f]{8}) <([\w.$]+)>:", line)
    if m:
        cur = m[2]
        addrs[cur].add(int(m[1], 16))
        funcs[cur] = []
        continue
    m = re.match(r"^\s*([0-9a-f]+):\s+(.*)$", line)
    if m and cur:
        funcs[cur].append((int(m[1], 16), m[2].strip()))

AREGS = ["a0", "a1", "a2", "a3"]
NODEST = ("sw", "sh", "sb", "sd", "swc1", "sdc1", "swl", "swr", "b", "beq", "bne", "beqz", "bnez", "blez", "bgtz",
          "bltz", "bgez", "beql", "bnel", "beqzl", "bnezl", "blezl", "bgtzl", "bltzl", "bgezl", "bc1t", "bc1f", "bc1tl",
          "bc1fl", "j", "jr", "jal", "jalr", "mult", "multu", "div", "divu", "dmult", "dmultu", "ddiv", "ddivu", "mthi",
          "mtlo", "c.eq.s", "c.lt.s", "c.le.s", "c.eq.d", "c.lt.d", "c.le.d", "nop", "break", "sync", "cache", "teq",
          "tne", "ctc1")


def dest(ins):
    parts = ins.split(None, 1)
    op = parts[0]
    if op in NODEST or op.startswith("c.") or len(parts) < 2:
        return None
    ops = [o.strip() for o in parts[1].split(",")]
    if op in ("mtc1", "dmtc1"):
        return ops[1]
    return ops[0]


def enclosing(path, lineno):
    """The function the line is in, and the #define renames in force there."""
    lines = open(path, errors="replace").read().split("\n")
    defs = {}
    fn = None
    for i, l in enumerate(lines[:lineno]):
        m = re.match(r"\s*#\s*define\s+(\w+)\s+(\w+)\s*$", l)
        if m:
            defs[m[1]] = m[2]
        m = re.match(r"\s*#\s*undef\s+(\w+)", l)
        if m:
            defs.pop(m[1], None)
        m = re.match(r"^[A-Za-z_][\w\s\*]*?\b(\w+)\s*\([^;]*$", l)
        if m and m[1] not in ("if", "while", "for", "switch", "return") and not l.startswith((" ", "\t")):
            fn = (m[1], i)
    return fn, defs, lines


# every name of an address (objdump labels each with one of them)
byaddr = {a: n for n, s in addrs.items() for a in s}
nm = subprocess.run([objdump.replace("objdump", "nm"), elf], capture_output=True, text=True, env=env).stdout
for line in nm.splitlines():
    m = re.match(r"([0-9a-f]{8}) [Tt] (\S+)", line)
    if m and int(m[1], 16) in byaddr:
        a = int(m[1], 16)
        addrs[m[2]].add(a)
        if m[2] not in funcs:
            funcs[m[2]] = funcs[byaddr[a]]

fixes_out = None
if "--fixes" in sys.argv:
    fixes_out = open(sys.argv[sys.argv.index("--fixes") + 1], "w")


def param_names(lines, i):
    """The parameter names of the definition starting on lines[i]."""
    t = ""
    while i < len(lines) and "{" not in t:
        t += lines[i] + "\n"
        i += 1
    t = t[t.index("(") + 1:]
    depth, cur, ps = 0, "", []
    for c in t:
        if c == "(":
            depth += 1
        elif c == ")":
            if depth == 0:
                break
            depth -= 1
        if c == "," and depth == 0:
            ps.append(cur)
            cur = ""
        else:
            cur += c
    ps.append(cur)
    names = []
    for p in ps:
        m = re.search(r"\(\s*\*\s*(\w+)\s*\)", p) or re.search(r"(\w+)\s*(?:\[[^\]]*\])?\s*$", p.strip())
        names.append(m[1] if m and p.strip() not in ("void", "") else None)
    return names


def writes(addr, reg, depth=0, seen=None):
    """Whether the function at addr (or one it calls) can change reg."""
    seen = seen if seen is not None else set()
    if addr in seen:
        return False
    seen.add(addr)
    name = byaddr.get(addr)
    if name is None or depth > 4:
        return True
    for a, ins in funcs[name]:
        if ins.startswith("jalr"):
            return True
        mm = re.match(r"jal\s+([0-9a-f]+)", ins)
        if mm and writes(int(mm[1], 16), reg, depth + 1, seen):
            return True
        if dest(ins) == reg:
            return True
    return False


def provenance(body, j, reg):
    """What reg holds at the call body[j]: its last write before it."""
    if dest(body[j + 1][1]) == reg:
        return f"{body[j + 1][1]} (delay slot)"
    targets = set()
    for a, ins in body:
        mm = re.match(r"(?:b\w*|j)\s+.*?([0-9a-f]{8})\b", ins)
        if mm:
            targets.add(int(mm[1], 16))
    branchy = False
    through = []
    what = f"incoming {reg}"
    for i in range(j - 1, -1, -1):
        a, ins = body[i]
        if body[i + 1][0] in targets:
            branchy = True
        mm = re.match(r"jal\s+([0-9a-f]+)", ins)
        if mm and not writes(int(mm[1], 16), reg):
            through.append(ins.split(None, 1)[1].split("<")[-1].rstrip(">"))
            continue  # leaves reg alone: what was there before is still there
        if re.match(r"jalr?\b", ins):
            what = f"after call {ins.split(None, 1)[1]}"
            break
        if dest(ins) == reg:
            what = f"{ins} @{a:08x}"
            break
    return what + (f" (kept through {', '.join(through)})" if through else "") + \
        (" (branch target between)" if branchy else "")


if "--exit" in sys.argv:
    # what a0-a3 hold when the function returns (each jr ra)
    name = sys.argv[sys.argv.index("--exit") + 1]
    body = funcs[name]
    for j, (a, ins) in enumerate(body):
        if re.match(r"jr\s+ra\b", ins):
            print(f"{a:08x}: " + "; ".join(f"{r}: {provenance(body, j, r)}" for r in AREGS))
    sys.exit(0)

if "--callers" in sys.argv:
    # every call of a function, with what a0-a3 hold there
    name = sys.argv[sys.argv.index("--callers") + 1]
    taddrs = addrs[name]
    done = set()
    for fname, body in funcs.items():
        if id(body) in done:
            continue
        done.add(id(body))
        for j, (a, ins) in enumerate(body):
            mm = re.match(r"jal\s+([0-9a-f]+)", ins)
            if mm and int(mm[1], 16) in taddrs:
                print(f"{a:08x} in {fname}: " + "; ".join(f"{r}: {provenance(body, j, r)}" for r in AREGS))
    sys.exit(0)

findings = []
for line in sys.stdin:
    m = re.match(r"\s*(src/\S+?):(\d+): (\w+) declared \((.*?)\) and called with (\d+) argument\(s\); defined with (\d+)", line)
    if m and int(m[5]) < int(m[6]):
        findings.append((m[1], int(m[2]), m[3], int(m[5]), int(m[6])))

for path, lineno, callee, ncall, ndef in findings:
    fn, defs, lines = enclosing(os.path.join(decomp, path), lineno)
    head = f"{path}:{lineno}: {callee}() passes {ncall} of {ndef}"
    if not fn:
        print(head, "- no enclosing function found")
        continue
    caller = defs.get(fn[0], fn[0])
    target = defs.get(callee, callee)
    body = funcs.get(caller)
    if body is None or target not in addrs:
        print(head, f"- {caller} or {target} not in the original's symbols")
        continue
    taddrs = addrs[target]
    # which call of the callee in this function (source order = code order, mostly)
    k = sum(len(re.findall(r"\b" + callee + r"\s*\(", l)) for l in lines[fn[1] + 1:lineno - 1])
    jals = [i for i, (a, ins) in enumerate(body) if re.match(r"jal\s+([0-9a-f]+)", ins) and
            int(re.match(r"jal\s+([0-9a-f]+)", ins)[1], 16) in taddrs]
    if not jals:
        print(head, f"- no jal to {target} in {caller}")
        continue
    j = jals[min(k, len(jals) - 1)]
    note = "" if len(jals) == 1 else f" (call {min(k, len(jals) - 1) + 1} of {len(jals)})"
    targets = set()
    for a, ins in body:
        mm = re.match(r"(?:b\w*|j)\s+.*?([0-9a-f]{8})\b", ins)
        if mm:
            targets.add(int(mm[1], 16))
    res = []
    for r in range(ncall, ndef):
        if r >= 4:
            res.append(f"arg{r}: stack")
        else:
            res.append(f"{AREGS[r]}: {provenance(body, j, AREGS[r])}")
    print(f"{head}{note} in {caller}: " + "; ".join(res))
    if fixes_out and all(re.match(r"a\d: incoming a\d", r) for r in res):
        names = param_names(lines, fn[1])
        args = []
        for r in res:
            k = int(r[r.index("incoming a") + 10])
            nm = names[k] if k < len(names) else None
            # a parameter assigned before the call no longer holds what came in
            between = "\n".join(lines[fn[1] + 1:lineno - 1])
            if not nm or re.search(r"(?<![\w.>])" + nm + r"\s*(?:[-+*/|&^]?=(?!=)|\+\+|--)|&\s*" + nm + r"\b", between):
                args = None
                break
            args.append(nm)
        if args:
            fixes_out.write(f"{path}:{lineno} {callee}: {', '.join(args)}\n")
        else:
            fixes_out.write(f"# {path}:{lineno} {callee}: by hand ({'; '.join(res)})\n")
    elif fixes_out:
        fixes_out.write(f"# {path}:{lineno} {callee}: by hand ({'; '.join(res)})\n")
