#!/usr/bin/env python3
"""Gather a code overlay object's variables into one data and one bss
section per overlay: ggaov_<overlay>_data and ggaov_<overlay>_bss.

On the N64 a code overlay is copied in from the cartridge each time the game
loads its file: its variables start from their initial values again. The
Wii links every overlay at once, so gga_stubs.c keeps a copy of each
overlay's initial data and puts it back (and clears its bss) when the game
loads that overlay. The linker provides __start_/__stop_ symbols for these
sections (their names are C identifiers).

Usage: ovl_sections.py <object> <overlay>   (rewrites the object in place)
"""
import subprocess
import sys

obj, ovl = sys.argv[1:3]
out = subprocess.run(["powerpc-eabi-readelf", "-S", "-W", obj], capture_output=True, text=True, check=True).stdout
args = []
for line in out.splitlines():
    p = line.replace("[ ", "[").split()
    if len(p) < 3 or not p[0].startswith("["):
        continue
    name = p[1]
    if name == ".data" or name.startswith(".data."):
        args += ["--rename-section", f"{name}=ggaov_{ovl}_data"]
    elif name == ".bss" or name.startswith(".bss."):
        args += ["--rename-section", f"{name}=ggaov_{ovl}_bss"]
if args:
    subprocess.run(["powerpc-eabi-objcopy", *args, obj], check=True)
