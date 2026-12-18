#!/usr/bin/env python3
"""The decomp's link layout (versions/port_layout.us.json) as `readelf -s -W`
text, for the runtime's tools that read N64 symbols from an ELF
(gen_layout.py, gen_n64_syms.py, static_checks.py). Turok 2 has no N64 ELF
here: building one needs SN64's compiler.

Usage: layout2readelf.py <port_layout.json> > n64_syms.txt
"""
import json
import sys

d = json.load(open(sys.argv[1]))
# Sections holding code (SHF_EXECINSTR): their untyped names are labels in
# code; elsewhere an untyped name is data (the decomp's data names mostly
# come from assembly and carry no type), written as OBJECT.
code = {i for i, s in enumerate(d["sections"]) if s.get("flags", 0) & 4}
print("Symbol table '.symtab' contains %d entries:" % len(d["symbols"]))
print("   Num:    Value  Size Type    Bind   Vis      Ndx Name")
for i, (name, value, size, ndx, typ) in enumerate(d["symbols"]):
    kind = typ.replace("STT_", "")
    if kind == "NOTYPE" and isinstance(ndx, int) and ndx not in code:
        kind = "OBJECT"
    if ndx == "SHN_UNDEF":
        ndx = "UND"
    elif ndx == "SHN_ABS":
        ndx = "ABS"
    if not name:
        continue
    print(f"{i:6d}: {value & 0xFFFFFFFF:08x} {size:5d} {kind:<7} GLOBAL DEFAULT {ndx:>4} {name}")
