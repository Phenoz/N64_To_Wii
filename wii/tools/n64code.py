"""The original game's machine code, function by function, for the checks.

functions(root, game) -> ({name: [(address, instruction)]}, {address: {names}})

From the decomp's N64 ELF (game.conf n64_elf). A decomp that makes none has a
list of its functions' addresses and sizes; the code is cut out of the ROM
(the one the tests run, in wii/dolphin-user) or, for a game that is packed in
it, of the unpacked image: listed() below.
"""
import collections
import os
import re
import subprocess
import tempfile


def _conf(root, game):
    path = os.path.join(root, "wii", game, "game.conf")
    return dict(l.strip().split("=", 1) for l in open(path) if "=" in l and not l.startswith("#"))


def _tool(root, name, *args):
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = os.path.join(root, "toolchain", "mips", "usr", "lib", "x86_64-linux-gnu")
    exe = os.path.join(root, "toolchain", "mips", "usr", "bin", "mips-linux-gnu-" + name)
    return subprocess.run([exe, *args], capture_output=True, text=True, env=env).stdout


def listed(root, game, decomp):
    """([(name, address, size)], [(file, offset in it, address, length)])"""
    def path(*p):
        return os.path.join(decomp, *p)

    def toml(*p):
        return [(m[1], int(m[2], 16), int(m[3], 16)) for m in
                re.finditer(r'^[^#\n]*name = "([^"]+)", vram = (0x[0-9a-fA-F]+), size = (0x[0-9a-fA-F]+)',
                            open(path(*p)).read(), re.M)]

    def rows(*p):
        return [l.rstrip("\n").split("\t") for l in open(path(*p)) if not l.startswith("#")]

    rom = os.path.join(root, "wii", "dolphin-user", "Load", "WiiSDSync", "n64wii", game, game + ".z64")
    mb = 0x100000
    if game in ("bt1", "bt2"):
        return toml("config", "us", "recomp_function_boundaries.toml"), [(rom, 0x1000, 0x80071000, mb)]
    if game == "rugrats":
        return toml("analysis", "survey", "functions.toml"), [(rom, 0x1000, 0x80000400, mb)]
    if game in ("elmola", "elmonj"):
        names = collections.defaultdict(list)
        for f in os.listdir(decomp):
            if re.match(r"symbols\.\w+\.tsv$", f):
                for r in rows(f):
                    names[int(r[0], 16)].append(r[1])
        out = []
        for r in rows("tools", "flags.tsv"):
            a, n = int(r[1], 16), int(r[2])
            out += [(x, a, n) for x in {os.path.basename(r[0]).split(".")[0], f"func_{a:08X}", *names[a]}]
        return out, [(rom, 0x1000, 0x80000400, mb)]
    if game == "jeopardy":
        return [(r[1], int(r[2], 16), int(r[3], 16)) for r in rows("link", "units.tsv")[1:]], [(rom, 0x1000, 0x80000400, mb)]
    if game == "wof":
        return [(r[1], int(r[2], 16), int(r[3], 16)) for r in rows("source-accounted.tsv")[1:]], [(rom, 0x1000, 0x80000400, mb)]
    if game == "turok2":
        import json
        d = json.load(open(path("versions", "port_layout.us.json")))
        return ([(n, a & 0xFFFFFFFF, size) for n, a, size, ndx, kind in d["symbols"] if kind == "STT_FUNC" and size],
                [(rom, s["rom"], s["addr"], s["size"]) for s in d["sections"] if s.get("flags", 0) & 4 and "rom" in s])
    if game == "thps":
        out = []
        for l in open(path("config", "functions.csv")):
            p = l.split(",")
            if p[0].startswith("0x"):
                out.append((p[2], int(p[0], 16), int(p[1], 16)))
        return out, [(os.path.join(root, "wii", "out", "thps-work", "main.bin"), 0, 0x80016AC0, mb)]
    return [], []


def functions(root, game):
    conf = _conf(root, game)
    decomp = os.path.join(root, conf["decomp"])
    names = collections.defaultdict(set)
    if conf.get("n64_elf"):
        elf = os.path.join(decomp, conf["n64_elf"])
        if not os.path.exists(elf):
            return {}, {}
        for line in _tool(root, "readelf", "-s", "-W", elf).splitlines():
            p = line.split()
            if len(p) >= 8 and p[3] == "FUNC" and re.match(r"[0-9a-f]{8}$", p[1]):
                names[int(p[1], 16)].add(p[7])
        out = _tool(root, "objdump", "-d", "--no-show-raw-insn", "-z", elf)
        # overlays share addresses, so the functions are taken as objdump
        # lists them, not by address
        funcs, cur = {}, None
        for line in out.splitlines():
            m = re.match(r"^([0-9a-f]{8}) <([\w.$]+)>:", line)
            if m:
                cur = []
                for n in names.get(int(m[1], 16), {m[2]}) | {m[2]}:
                    if n == m[2] or n not in funcs:
                        funcs[n] = cur
                continue
            m = re.match(r"^\s*([0-9a-f]+):\s+(.*)$", line)
            if m and cur is not None:
                cur.append((int(m[1], 16), re.sub(r"\s+", " ", m[2].strip())))
        return funcs, names
    funcs, code = {}, {}
    syms, maps = listed(root, game, decomp)
    for file, off, vram, length in maps:
        if not os.path.exists(file):
            continue
        with tempfile.NamedTemporaryFile(suffix=".bin") as t, open(file, "rb") as f:
            f.seek(off)
            t.write(f.read(length))
            t.flush()
            out = _tool(root, "objdump", "-D", "-b", "binary", "-m", "mips:4300", "-EB", "-z", "--no-show-raw-insn",
                        f"--adjust-vma={vram:#x}", t.name)
        for line in out.splitlines():
            m = re.match(r"^\s*([0-9a-f]+):\s+(.*)$", line)
            if m:
                code[int(m[1], 16)] = re.sub(r"\s+", " ", m[2].strip())
    for name, a, size in syms:
        names[a].add(name)
        body = [(x, code[x]) for x in range(a, a + size, 4) if x in code]
        if body:
            funcs[name] = body
    return funcs, names
