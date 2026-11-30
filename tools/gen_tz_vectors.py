#!/usr/bin/env python3
"""Vectors for tests/tz_test.c from Python's zoneinfo (an independent TZif implementation).
Writes OUTDIR/*.tzif (the exact files Python reads, plus synthetic footer-only zones that Python loads with ZoneInfo.from_file) and OUTDIR/vectors.txt:
  tz NAME UNIX UTOFF ISDST ABBR       the offset, DST flag and abbreviation Python reports at a UTC second
  loc NAME LOCAL UNIX                 the UTC second for a local wall-clock second (fold=0)
usage: gen_tz_vectors.py OUTDIR"""
import datetime as dt, io, os, random, struct, sys, zoneinfo
out_dir = sys.argv[1]; os.makedirs(out_dir, exist_ok=True)
rnd = random.Random(11)
ZONES = """UTC America/New_York America/Chicago America/Denver America/Los_Angeles America/Anchorage Pacific/Honolulu America/Sao_Paulo America/Argentina/Buenos_Aires
America/St_Johns America/Halifax America/Mexico_City America/Phoenix America/Santiago America/Caracas Europe/London Europe/Dublin Europe/Paris Europe/Berlin Europe/Moscow
Europe/Istanbul Africa/Cairo Africa/Johannesburg Africa/Lagos Africa/Casablanca Africa/Windhoek Asia/Dubai Asia/Kolkata Asia/Kathmandu Asia/Dhaka Asia/Bangkok Asia/Shanghai
Asia/Tokyo Asia/Seoul Asia/Tehran Asia/Jerusalem Asia/Pyongyang Australia/Sydney Australia/Adelaide Australia/Lord_Howe Pacific/Auckland Pacific/Chatham Pacific/Kiritimati
Antarctica/Troll America/Nuuk Etc/GMT+5""".split()
def find(name):
    for p in zoneinfo.TZPATH:
        f = os.path.join(p, name)
        if os.path.isfile(f): return f
    raise SystemExit("no tz file for " + name)
def flat(name): return name.replace("/", "_") + ".tzif"
f = open(os.path.join(out_dir, "vectors.txt"), "w")
UTC = dt.timezone.utc
def info(z, t):
    d = dt.datetime.fromtimestamp(t, z)
    return int(d.utcoffset().total_seconds()), 1 if d.dst() else 0, d.tzname()
def emit_tz(name, z, t):
    o, d, a = info(z, t); f.write(f"tz {name} {t} {o} {d} {a}\n")
def emit_loc(name, z, local):
    d = dt.datetime(1970, 1, 1) + dt.timedelta(seconds=local)
    f.write(f"loc {name} {local} {int(d.replace(tzinfo=z, fold=0).timestamp())}\n")
def boundaries(z, lo, hi, step):
    """every instant in [lo,hi) where (offset, dst, abbreviation) changes, found by scanning and bisecting"""
    out, prev, t = [], info(z, lo), lo
    while t < hi:
        n = t + step; cur = info(z, n)
        if cur != prev:
            a, b = t, n
            while b - a > 1:
                m = (a + b) // 2
                if info(z, m) == prev: a = m
                else: b = m
            out.append(b); prev = cur
        t = n
    return out
def exercise(name, z, with_scan):
    ts = set(rnd.randint(-2_000_000_000, 4_300_000_000) for _ in range(600)) | set(rnd.randint(1_500_000_000, 2_300_000_000) for _ in range(600))
    if with_scan:
        for b in boundaries(z, 0, 4_102_444_800, 6 * 3600 + 7):
            for d in (-3601, -2, -1, 0, 1, 2, 3599, 3600, 3601): ts.add(b + d)
    for t in sorted(ts): emit_tz(name, z, t)
    locs = set(rnd.randint(-1_000_000_000, 4_300_000_000) for _ in range(500))
    if with_scan:
        for b in boundaries(z, 0, 4_102_444_800, 6 * 3600 + 7):
            o = info(z, b)[0]
            for d in range(-7200, 7201, 900): locs.add(b + o + d); locs.add(b + o + d + 1)
    for l in sorted(locs): emit_loc(name, z, l)
for name in ZONES:
    src = find(name); data = open(src, "rb").read()
    open(os.path.join(out_dir, flat(name)), "wb").write(data)
    exercise(name, zoneinfo.ZoneInfo(name), True)
# NOTE: the plain day-of-year form ("AAA5BBB,59,300/3") is not compared: CPython's zoneinfo takes the zero-based n as one-based-minus-one (it puts n=59 on Feb 28),
# which contradicts POSIX (n is zero-based: 59 is Mar 1, or Feb 29 in a leap year); tests/tz_test.c checks that form against hand-computed instants instead.
# ---- synthetic zones with no transitions at all: everything comes from the POSIX footer ----
def synth(footer, std_off, std_abbr=b"STD"):
    # a TZif v2 file with one local time type and a footer; the v1 block is the same shape, empty of transitions
    def block(wide):
        return struct.pack(">iBB", std_off, 0, 0) + std_abbr + b"\0"
    hdr = lambda: b"TZif2" + bytes(15) + struct.pack(">6I", 0, 0, 0, 0, 1, len(std_abbr) + 1)
    return hdr() + block(False) + hdr() + block(True) + b"\n" + footer.encode() + b"\n"
FOOTERS = ["EST5EDT,M3.2.0,M11.1.0", "CET-1CEST,M3.5.0,M10.5.0/3", "AEST-10AEDT,M10.1.0,M4.1.0/3", "<-03>3", "<+0530>-5:30", "NZST-12NZDT,M9.5.0,M4.1.0/3",
           "<-0330>3:30<-0230>,M3.2.0,M11.1.0", "IST-1GMT0,M10.5.0,M3.5.0/1", "<-02>2<-01>,M3.5.0/-1,M10.5.0/0", "AAA5BBB,J60/2,J300", "AAA3BBB,J1/0,J365/24",
           "AAA3BBB,J60,J61", "AAA3BBB,M2.5.0/22,M3.1.6/1", "<+03>-3", "UTC0", "<+1245>-12:45<+1345>,M9.5.0/2:45,M4.1.0/3:45", "AAA-14BBB,M3.2.0/-2:30,M11.1.0/26",
           "AAA4:30BBB3:15,M10.2.5/1:45:30,M4.4.2/0:00:30", "AAA3BBB,M3.5.0,M10.5.0"]
for i, ft in enumerate(FOOTERS):
    name = f"Synth/{i}"; import re
    m = re.match(r"(<[^>]+>|[A-Za-z]+)([+-]?\d+(?::\d+){0,2})", ft); sign = -1 if not m.group(2).startswith("-") else 1
    parts = [int(x) for x in m.group(2).lstrip("+-").split(":")]; secs = sign * (parts[0] * 3600 + (parts[1] * 60 if len(parts) > 1 else 0) + (parts[2] if len(parts) > 2 else 0))
    blob = synth(ft, secs)
    open(os.path.join(out_dir, flat(name)), "wb").write(blob)
    z = zoneinfo.ZoneInfo.from_file(io.BytesIO(blob), key=name)
    exercise(name, z, True)
f.close()
print("wrote", len(ZONES), "real zones and", len(FOOTERS), "synthetic ones to", out_dir)
