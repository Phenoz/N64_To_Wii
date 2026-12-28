#!/usr/bin/env python3
"""number_check.sh's list: "<test> <file>:<line> <what>" lines from stdin, one
line for each place with the tests that reached it. Of the indexes past the
end of an array only those of a function's own arrays (ALL=1: every one).

Usage: number_places.py <the game's folder> < lines
"""
import collections
import os
import re
import sys

folder = sys.argv[1]
everything = os.environ.get("ALL", "0") == "1"
sources = {}


def source(name):
    if name not in sources:
        # Some Makefiles compile from the decomp's folder.
        decomp = os.path.join(folder, "..", "..", os.path.basename(os.path.abspath(folder)) + "-decomp")
        sources[name] = []
        for path in [name] if os.path.isabs(name) else [os.path.join(folder, name), os.path.join(decomp, name)]:
            if os.path.exists(path):
                sources[name] = open(path, errors="replace").read().split("\n")
                break
    return sources[name]


def own_array(name, line):
    """Is an array indexed on this line declared inside the function?"""
    text = source(name)
    if line > len(text):
        return True  # no source to look at: list it
    # A statement may go over several lines: this one and the next two.
    used = set(re.findall(r"(?<![\w.>])(\w+)\s*\[", " ".join(text[line - 1:line + 2])))
    for back in range(line - 1, -1, -1):
        found = re.match(r"\s+(?!return\b|extern\b|static\b)[A-Za-z_][\w \t*]*?[ \t*](\w+(?:\s*\[[^\]]*\])+.*;)", text[back])
        if found and used & set(re.findall(r"(\w+)\s*\[", found[1])):
            return True
        if text[back].startswith("}"):
            break
    return False


places = collections.OrderedDict()
hidden = set()
for entry in sys.stdin:
    test, where, what = entry.rstrip("\n").split(" ", 2)
    name, _, line = where.rpartition(":")
    if what.startswith("index ") and not everything and not own_array(name, int(line)):
        hidden.add(where)
        continue
    key = where, what.split(" ")[0], what.split(" past ")[-1] if " past " in what else ""
    places.setdefault(key, (what, []))[1].append(test)
for (where, *_), (what, tests) in places.items():
    print("%s %s  (%d tests: %s)" % (os.path.relpath(where, folder) if os.path.isabs(where) else where, what,
                                      len(tests), " ".join(tests[:3])))
print("%d places" % len(places) + (", %d indexes past a global array or one in a structure not listed (ALL=1)" % len(hidden)
                                   if hidden else ""))
