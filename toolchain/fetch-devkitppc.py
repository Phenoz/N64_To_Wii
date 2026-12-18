#!/usr/bin/env python3
"""Fetch devkitPPC + libogc from devkitPro's official Docker Hub image
(devkitpro/devkitppc) without Docker or root, and unpack /opt/devkitpro
into ./devkitpro next to this script.

Usage: python3 fetch-devkitppc.py [tag]
"""
import hashlib
import json
import os
import sys
import tarfile
import urllib.request

REPO = "devkitpro/devkitppc"
TAG = sys.argv[1] if len(sys.argv) > 1 else "20261102"
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "devkitpro")
CACHE = os.path.join(HERE, "layers")
PREFIX = "opt/devkitpro/"

ACCEPT = ", ".join([
    "application/vnd.oci.image.index.v1+json",
    "application/vnd.docker.distribution.manifest.list.v2+json",
    "application/vnd.oci.image.manifest.v1+json",
    "application/vnd.docker.distribution.manifest.v2+json",
])


def get(url, headers=None):
    return urllib.request.urlopen(urllib.request.Request(url, headers=headers or {}))


token = json.load(get(
    f"https://auth.docker.io/token?service=registry.docker.io&scope=repository:{REPO}:pull"
))["token"]
auth = {"Authorization": f"Bearer {token}"}


def manifest(ref):
    return json.load(get(f"https://registry-1.docker.io/v2/{REPO}/manifests/{ref}",
                         {**auth, "Accept": ACCEPT}))


m = manifest(TAG)
if "manifests" in m:  # multi-arch index: pick linux/amd64
    digest = next(x["digest"] for x in m["manifests"]
                  if x["platform"]["architecture"] == "amd64" and x["platform"]["os"] == "linux")
    m = manifest(digest)

os.makedirs(CACHE, exist_ok=True)
os.makedirs(OUT, exist_ok=True)

for i, layer in enumerate(m["layers"]):
    digest = layer["digest"]
    path = os.path.join(CACHE, digest.replace(":", "_"))
    if not (os.path.exists(path) and os.path.getsize(path) == layer["size"]):
        print(f"layer {i + 1}/{len(m['layers'])}: downloading {layer['size'] >> 20} MB", flush=True)
        h = hashlib.sha256()
        with get(f"https://registry-1.docker.io/v2/{REPO}/blobs/{digest}", auth) as r, \
                open(path + ".part", "wb") as f:
            while chunk := r.read(1 << 20):
                f.write(chunk)
                h.update(chunk)
        if "sha256:" + h.hexdigest() != digest:
            sys.exit(f"checksum mismatch for {digest}")
        os.rename(path + ".part", path)
    n = 0
    with tarfile.open(path) as t:
        for member in t:
            name = member.name.lstrip("./")
            if not name.startswith(PREFIX) or "/.wh." in "/" + name:
                continue
            member.name = name[len(PREFIX):]
            if not member.name:
                continue
            if member.islnk():  # hard links are stored with full in-image paths
                member.linkname = member.linkname.lstrip("./")[len(PREFIX):]
            t.extract(member, OUT, filter="tar")
            n += 1
    print(f"layer {i + 1}/{len(m['layers'])}: extracted {n} entries", flush=True)

print("done ->", OUT)
