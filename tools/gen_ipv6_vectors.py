#!/usr/bin/env python3
"""Vectors for tests/ipv6addr_test.c from Python's ipaddress. usage: gen_ipv6_vectors.py OUT"""
import ipaddress, random, sys
r = random.Random(5); out = open(sys.argv[1], "w")
def addr():
    g = [r.choice([0, 0, 0, r.randrange(1, 16), r.randrange(65536), r.randrange(65536)]) for _ in range(8)]
    return ipaddress.IPv6Address(int("".join(f"{x:04x}" for x in g), 16))
cases = [addr() for _ in range(4000)] + [ipaddress.IPv6Address(x) for x in ("::", "::1", "1::", "fe80::1", "2001:db8::", "1:0:0:2:0:0:0:3", "1:0:0:2:0:0:3:4", "0:0:1:0:0:0:0:1", "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff", "1:2:3:4:5:6:7:8", "0:1:0:1:0:1:0:1", "1:0:2:0:3:0:4:0")]
for a in cases:
    out.write(f"fmt {a.packed.hex()} {a.compressed}\n")
    out.write(f"ok {a.compressed} {a.packed.hex()}\n"); out.write(f"ok {a.exploded} {a.packed.hex()}\n")
    out.write(f"ok {a.compressed.upper()} {a.packed.hex()}\n")
for bad in ["", ":", ":::", "1:2:3:4:5:6:7", "1:2:3:4:5:6:7:8:9", "1::2::3", "12345::1", "g::1", "1:2:3:4:5:6:7:8::", "::1:2:3:4:5:6:7:8", ":1:2:3:4:5:6:7", "1:2:3:4:5:6:7:", "fe80::1%eth0", "1.2.3.4", "::ffff:1.2.3.4", "2001:db8:::1", "1::2:", "1: :2", " ::1", "::1 ", "-1::", "0x1::1"]:
    try: ipaddress.IPv6Address(bad); ok = True
    except ValueError: ok = False
    if not ok and bad.strip() == bad and bad and " " not in bad: out.write(f"bad {bad}\n")
out.close()
