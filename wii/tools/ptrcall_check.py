#!/usr/bin/env python3
"""Calls through function pointers that leave out an argument the original passed.

    source toolchain/env.sh
    wii/tools/ptrcall_check.py <game> [game ...]     (2-4 minutes a game)

A decomp that calls `o->vt->fn(o)` where the N64 code also set a1 works on the
N64 (the register holds the value anyway) and compiles to nearly the same code,
but on the Wii the callee gets whatever the register was left with. Tony Hawk's
level objects ran the wrong script commands that way. static_checks.py's
arg-count sees calls by name only; a pointer's type says nothing about what it
points to, so this compares each call with the original's machine code.

The game is compiled once more, in a folder of its own that is deleted
afterwards, with GCC writing down every call (-fdump-tree-gimple-raw). In the
original's disassembly each jalr is walked back to the call before it to see
which argument registers and stack slots were set in between. A call that sets
more of them than the C passes is listed:

  sure   nothing else reads the register before the call: it is an argument
  maybe  the value is also compared, stored or computed with in between, so it
         may be a leftover; or the register still holds the caller's own
         parameter, untouched. Look at what the functions the pointer can hold
         take.

A register only used as the address of a load or store (the table the pointer
came from) is a leftover, and so is one with the register before it not set.
ALL=1 lists those too. A double or a struct passed by value counts as one
argument in the C and two or more registers in the original: harmless.
KEEP=<folder> keeps what GCC wrote down there and uses it the next time.
"""
import collections
import difflib
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(os.path.dirname(here))
sys.path.insert(0, here)
from n64code import functions  # noqa: E402

AREGS = ["a0", "a1", "a2", "a3"]
NODEST = {"sw", "sh", "sb", "sd", "swc1", "sdc1", "swl", "swr", "b", "beq", "bne", "beqz", "bnez", "blez", "bgtz",
          "bltz", "bgez", "beql", "bnel", "beqzl", "bnezl", "blezl", "bgtzl", "bltzl", "bgezl", "bc1t", "bc1f", "bc1tl",
          "bc1fl", "j", "jr", "jal", "jalr", "mult", "multu", "div", "divu", "dmult", "dmultu", "ddiv", "ddivu", "mthi",
          "mtlo", "nop", "break", "sync", "cache", "teq", "tne", "ctc1"}


def regs(ins):
    """(register written, registers read) of an instruction."""
    p = ins.split(None, 1)
    op = p[0]
    if len(p) < 2:
        return None, set()
    ops = [o.strip() for o in p[1].split(",")]
    names = [re.findall(r"\b([a-z][a-z0-9]{1,2})\b", o) for o in ops]
    if op in NODEST or op.startswith("c."):
        return None, {n for o in names for n in o}
    if op in ("mtc1", "dmtc1"):
        return (ops[1] if len(ops) > 1 else None), set(names[0])
    return ops[0], {n for o in names[1:] for n in o}


def scratch(ins, reg):
    """Whether ins reads reg only as an address, or copies it to a local."""
    m = re.match(r"\w+ (\w+),-?\w*\((\w+)\)$", ins)
    if not m:
        return False
    return m[2] == reg and not (ins[0] == "s" and m[1] == reg) or m[2] == "sp"


JUMP = re.compile(r"(j|b|jr)\b(?!al)")


def before(body, j):
    """The instructions that ran before the call body[j], last one first, back
    to the call before it. Where the code above ends in a jump, on from the
    first branch that leads here."""
    if j + 1 < len(body):
        yield body[j + 1][1]
    i, hops = j - 1, 0
    while i >= 0:
        if i and re.match(r"jalr?\b", body[i - 1][1]):
            return  # body[i] is the delay slot of the call before
        if i and JUMP.match(body[i - 1][1]):
            here, src = body[i + 1][0], None
            for k, (a, ins) in enumerate(body):
                m = re.match(r"(b\w*|j)\s.*?(?:0x([0-9a-f]+)$|\b([0-9a-f]{6,8})\b)", ins)
                if m and int(m[2] or m[3], 16) == here:
                    src = k
                    break
            hops += 1
            if src is None or hops > 3 or src + 1 >= len(body):
                return
            yield body[src + 1][1]  # its delay slot
            i = src
        yield body[i][1]
        i -= 1
    yield "entry"  # no call since the function began


def set_args(body, j):
    """Arguments set for the call body[j]: ({index: 'sure'|'maybe'|'no'}, text).
    'own': the register holds what the function was called with."""
    got, text = {}, {}
    read, used = set(), set()  # read at all; read as more than an address
    for ins in before(body, j):
        if ins == "entry":
            for k in range(4):
                if k not in got:
                    got[k], text[k] = "own", f"what it was itself called with, its parameter {k + 1}"
            break
        w, r = regs(ins)
        if w in AREGS and AREGS.index(w) not in got:
            k = AREGS.index(w)
            got[k] = "maybe" if w in used else "no" if w in read or ins.startswith(("lui", "lwl", "lwr")) else "sure"
            text[k] = ins
        m = re.match(r"s[wd]c?1?\s+(\w+),(\d+)\(sp\)", ins)
        if m and 16 <= int(m[2]) < 48 and m[1] not in ("ra", "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "gp"):
            k = int(m[2]) // 4
            if k not in got:
                got[k] = "maybe"
                text[k] = ins
        read |= r
        used |= {x for x in r if not scratch(ins, x)}
    return got, text


def c_calls(dump):
    """{function: [number of parameters, [(callee or '*', number of arguments)]]}
    from GCC's dump."""
    res, fn, local = {}, None, set()
    for line in open(dump, errors="replace"):
        if line[:1] not in " \n<>" and "(" in line:
            head = line.strip()
            m = re.search(r"\b([A-Za-z_]\w*)\s*\(", re.sub(r"__attribute__\s*\(\(.*?\)\)", "", head))
            fn = m[1] if m else None
            local = set(re.findall(r"\(\*[^()]*\)\s*\([^()]*\)\s*(\w+)", head))
            depth, n = 0, 0
            for ch in head[head.index("("):]:
                depth += (ch == "(") - (ch == ")")
                n += ch == "," and depth == 1
            res.setdefault(fn, [0 if re.search(r"\(\s*(void)?\s*\)$", head) else n + 1, []])
            continue
        m = re.match(r"\s+.*\(\*[^()]*\)\s*\(.*\)\s*([\w.]+);", line)
        if m:
            local.add(m[1])
        at = re.match(r"\s*\[[^\]]*?:(\d+):\d+\]", line)
        line = re.sub(r"\[[^\]\[]*?:\d+:\d+\] ?", "", line)
        m = re.match(r"\s*gimple_call <(.*)>\s*$", line)
        if m and fn:
            parts, depth, cur, q = [], 0, "", None
            for ch in m[1]:
                if q:
                    q = None if ch == q else q
                elif ch in "\"'":
                    q = ch
                elif ch in "([{":
                    depth += 1
                elif ch in ")]}":
                    depth -= 1
                elif ch == "," and depth == 0:
                    parts.append(cur.strip())
                    cur = ""
                    continue
                cur += ch
            parts.append(cur.strip())
            callee = parts[0]
            # _12, D.1234, or gCallback.3_4: a pointer just read from a variable
            ind = re.match(r"(?:[A-Za-z_]\w*\.)?_?\d+(?:_\d+)?$", callee) or callee in local
            if callee.startswith("__builtin") or callee.startswith("."):
                continue
            what = (f" line {at[1]}" if at else "") + (f" {callee.split('.')[0]}()" if re.match(r"[A-Za-z_]\w*\.\d", callee) else "")
            res[fn][1].append(("*" if ind else callee.lstrip("&"), max(0, len(parts) - 2), what))
    return res


WRAPPER = """#!/usr/bin/env bash
c=0 o= p=
for x in "$@"; do [ "$x" = -c ] && c=1; [ "$p" = -o ] && o="$x"; p="$x"; done
[ $c = 1 ] || exec REAL "$@"
n="${o##*build/ptrcalls/}"
exec REAL "$@" -fdump-tree-gimple-raw-lineno="TMP/d/${n//\\//,}"
"""


def build(game, gdir, tmp, gcc):
    """Compiles the game with GCC writing every call into tmp/d."""
    for cc in ("powerpc-eabi-gcc", "powerpc-eabi-g++"):
        with open(f"{tmp}/bin/{cc}", "w") as f:
            f.write(WRAPPER.replace("REAL", os.path.join(os.path.dirname(gcc), cc)).replace("TMP", tmp))
        os.chmod(f"{tmp}/bin/{cc}", 0o755)
    r = subprocess.run(["bash", "-c", f"ulimit -v 4000000; nice -n 19 make -k -C {gdir} SHOTS=1 RT_CURRENT=1 "
                        f"BUILD=build/ptrcalls TARGET={game}-ptrcalls -j{os.environ.get('JOBS', '2')} {game}-ptrcalls.elf"],
                       env=dict(os.environ, PATH=tmp + "/bin:" + os.environ["PATH"]), capture_output=True, text=True)
    shutil.rmtree(gdir + "/build/ptrcalls", ignore_errors=True)
    for p in glob.glob(f"{gdir}/{game}-ptrcalls.*"):
        os.remove(p)
    return r


def check(game, everything):
    gdir = os.path.join(root, "wii", game)
    funcs, names = functions(root, game)
    if not funcs:
        print(f"{game}: no disassembly of the original (wii/tools/n64code.py)")
        return
    gcc = shutil.which("powerpc-eabi-gcc")
    if not gcc:
        sys.exit("no powerpc-eabi-gcc: source toolchain/env.sh")
    keep = os.environ.get("KEEP")
    tmp = os.path.join(keep, game) if keep else tempfile.mkdtemp()
    r = None
    try:
        if not os.path.isdir(tmp + "/d"):
            os.makedirs(tmp + "/bin", exist_ok=True)
            os.mkdir(tmp + "/d")
            r = build(game, gdir, tmp, gcc)
        cfuncs = {}
        for d in sorted(glob.glob(tmp + "/d/*.o")):
            if re.match(r"rt(-test)?,", os.path.basename(d)):
                continue
            for fn, (params, calls) in c_calls(d).items():
                if any(c[0] == "*" for c in calls):
                    cfuncs.setdefault(fn, (os.path.basename(d)[:-2].replace(",", "/"), calls, params))
    finally:
        if not keep:
            shutil.rmtree(tmp, ignore_errors=True)

    found, maybe, unlikely, partly, lost, seen = [], [], [], [], [], 0
    for fn, (where, calls, params) in sorted(cfuncs.items(), key=lambda x: x[1][0]):
        body = funcs.get(fn)
        if not body:
            lost.append(fn)
            continue
        ntok = []
        for j, (a, ins) in enumerate(body):
            m = re.match(r"jal\s+(?:0x)?([0-9a-f]+)", ins)
            if m:
                ntok.append((names.get(int(m[1], 16), {"?"}), j))
            elif re.match(r"jalr\b", ins):
                ntok.append(({"*"}, j))
        cn = [c[0] for c in calls]
        nn = [("*" if "*" in t else next((x for x in cn if x in t), sorted(t)[0])) for t, _ in ntok]
        cstar = [i for i, c in enumerate(cn) if c == "*"]
        nstar = [i for i, c in enumerate(nn) if c == "*"]
        if len(cstar) == len(nstar):
            pairs = list(zip(cstar, nstar))
        else:
            sm = difflib.SequenceMatcher(None, cn, nn, autojunk=False)
            pairs = [(b.a + k, b.b + k) for b in sm.get_matching_blocks() for k in range(b.size) if cn[b.a + k] == "*"]
        seen += len(pairs)
        for ci, ni in pairs:
            nargs = calls[ci][1]
            j = ntok[ni][1]
            got, text = set_args(body, j)
            # its own parameters: those it has, and the one after them in case
            # the decomp declares it with too few (`void f(void) { proc(); }`)
            extra = sorted(k for k in got if k >= nargs and (got[k] != "own" or k < max(params, nargs + 1) and k < 2 or k < params))
            if not extra:
                continue
            # an argument past the fourth is a local unless four are passed
            real, k = [], nargs
            while k in extra and got[k] != "no" and (k < 4 or nargs >= 4):
                real.append(k)
                k += 1
            sure = [k for k in real if got[k] == "sure"]
            line = (f"  {where}: {fn}{calls[ci][2] or f', call {cstar.index(ci) + 1} of {len(cstar)}'} (N64 {body[j][0]:08x}) "
                    f"passes {nargs}; the original set " +
                    ", ".join(f"{AREGS[k] if k < 4 else f'argument {k + 1}'} ({text[k]}{', also used' if got[k] in ('maybe', 'no') else ''})"
                              for k in extra))
            (found if sure else maybe if real else unlikely).append(line)
        if len(pairs) < len(cstar):
            partly.append(f"  {where}: {fn}: {len(cstar)} calls through pointers in the C, {len(nstar)} in the original: "
                         "not all compared")
    print(f"{game}: {len(found)} sure, {len(maybe)} maybe ({seen} calls through pointers compared"
          + (f"; {len(partly)} functions only partly" if partly else "")
          + (f"; {len(lost)} not found in the original" if lost else "") + ")")
    for x in found:
        print(x)
    if maybe:
        print(" maybe:")
    for x in maybe:
        print(x)
    if everything:
        print(" unlikely:")
        for x in unlikely + partly + [f"  not found: {x}" for x in lost]:
            print(x)
    if r and r.returncode:
        print("  the build did not finish: " + (r.stderr or r.stdout)[-300:].replace("\n", "\n    "))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    for g in sys.argv[1:]:
        check(g, os.environ.get("ALL") == "1")
