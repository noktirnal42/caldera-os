#!/usr/bin/env python3
"""Copy the compiled TZif files named in tools/zones.txt from the host's tz database into OUTDIR (keeping the Region/City layout), checking each is a TZif
file small enough for the kernel (16 KiB). usage: make-zoneinfo.py OUTDIR"""
import os, sys, zoneinfo
here = os.path.dirname(os.path.abspath(__file__)); out = sys.argv[1]
names = [l.strip() for l in open(os.path.join(here, "zones.txt")) if l.strip() and not l.startswith("#")]
total = 0
for name in names:
    src = next((os.path.join(p, name) for p in zoneinfo.TZPATH if os.path.isfile(os.path.join(p, name))), None)
    if not src: sys.exit("no tz data for " + name)
    data = open(src, "rb").read()
    assert data[:4] == b"TZif" and len(data) <= 16384, name
    dst = os.path.join(out, name); os.makedirs(os.path.dirname(dst), exist_ok=True); open(dst, "wb").write(data); total += len(data)
print(f"{len(names)} zones, {total} bytes")
