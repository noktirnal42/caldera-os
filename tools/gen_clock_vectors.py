#!/usr/bin/env python3
"""Vectors for tests/clock_test.c made with Python's datetime and an independent SNTP (RFC 4330) implementation.
Lines:  ut UNIX YYYY-MM-DD HH:MM:SS WEEKDAY      time conversion          ntp PACKETHEX T1 T4 OK OFFSET_US DELAY_US | ntp PACKETHEX T1 T4 ERR NAME
usage: gen_clock_vectors.py OUTFILE"""
import datetime as dt, random, struct, sys
out = open(sys.argv[1], "w"); rnd = random.Random(7)
UTC = dt.timezone.utc
def emit(*a): out.write(" ".join(str(x) for x in a) + "\n")
ts = [0, 1, 86399, 86400, 951782400, 951868799, 951868800, 1078012800, 1709251199, 1709251200, 1709337600, 4102444800, 4294967295, 4294967296, 253402300799, -1, -86400, -2208988800, -62135596800 + 86400 * 366]
ts += [rnd.randint(-2_000_000_000, 4_200_000_000) for _ in range(3000)] + [rnd.randint(1_700_000_000, 2_200_000_000) for _ in range(2000)]
for t in ts:
    d = dt.datetime(1970, 1, 1, tzinfo=UTC) + dt.timedelta(seconds=t)
    emit("ut", t, d.strftime("%Y-%m-%d"), d.strftime("%H:%M:%S"), (d.weekday() + 1) % 7)
NTP0 = 2208988800
def fixed(us):                                    # unix microseconds -> 32.32 NTP (era 0)
    s, f = divmod(us, 1_000_000); return ((s + NTP0) << 32) | (f * (1 << 32) // 1_000_000)
def from_fixed(x):
    s = (x >> 32) - NTP0
    if s < 1704067200: s += 1 << 32
    return s * 1_000_000 + ((x & 0xFFFFFFFF) * 1_000_000 >> 32)
def packet(li=0, vn=4, mode=4, stratum=2, origin=0, rx=0, tx=0):
    return struct.pack(">BBbb", (li << 6) | (vn << 3) | mode, stratum, 6, -20) + bytes(4) * 2 + b"GPS\0" + bytes(8) + struct.pack(">QQQ", origin, rx, tx)
def expect(pkt, t1, t4):
    if len(pkt) < 48: return "ERR SHORT"
    li, vn, mode = pkt[0] >> 6, (pkt[0] >> 3) & 7, pkt[0] & 7
    if mode != 4: return "ERR MODE"
    if vn not in (3, 4): return "ERR VERSION"
    if pkt[1] == 0 or pkt[1] > 15: return "ERR STRATUM"
    if li == 3: return "ERR UNSYNC"
    origin, rx, tx = struct.unpack(">QQQ", pkt[24:48])
    if origin != t1: return "ERR ORIGIN"
    if rx == 0 or tx == 0: return "ERR TIME"
    T1, T2, T3, T4 = from_fixed(t1), from_fixed(rx), from_fixed(tx), from_fixed(t4)
    delay = (T4 - T1) - (T3 - T2)
    if delay < -10000 or delay > 60_000_000: return "ERR DELAY"
    if T3 < T2: return "ERR TIME"
    off = int(((T2 - T1) + (T3 - T4)) / 2)           # C integer division truncates toward zero
    return f"OK {off} {max(delay, 0)}"
base = int(dt.datetime(2026, 11, 30, 14, 37, 12, tzinfo=UTC).timestamp()) * 1_000_000
for i in range(400):
    skew = rnd.choice([0, 1_500_000, -2_300_000, 86_400_000_000, -3_600_000_000, 31_536_000_000_000, rnd.randint(-10**12, 10**12)])
    rtt = rnd.randint(1_000, 400_000); proc = rnd.randint(0, 5_000)
    t1u = base + rnd.randint(0, 10**9); t1 = fixed(t1u) | rnd.randint(0, 0xFFFF)               # nonce bits in the fraction
    rxu = t1u + skew + rtt // 2; txu = rxu + proc; t4u = t1u + rtt + proc
    pkt = packet(origin=t1, rx=fixed(rxu), tx=fixed(txu)); t4 = fixed(t4u)
    emit("ntp", pkt.hex(), t1, t4, expect(pkt, t1, t4))
    # corrupted variants: each must be judged exactly as the reference says
    for variant in range(6):
        b = bytearray(pkt); k = rnd.choice([0, 1, 24, 27, 31, 32, 36, 40, 44, 47, rnd.randrange(48)]); b[k] ^= 1 << rnd.randrange(8)
        emit("ntp", bytes(b).hex(), t1, t4, expect(bytes(b), t1, t4))
    emit("ntp", pkt[:47].hex(), t1, t4, "ERR SHORT"); emit("ntp", packet(mode=5, origin=t1, rx=fixed(rxu), tx=fixed(txu)).hex(), t1, t4, "ERR MODE")
    emit("ntp", packet(stratum=0, origin=t1, rx=fixed(rxu), tx=fixed(txu)).hex(), t1, t4, "ERR STRATUM"); emit("ntp", packet(li=3, origin=t1, rx=fixed(rxu), tx=fixed(txu)).hex(), t1, t4, "ERR UNSYNC")
    emit("ntp", packet(origin=t1 ^ 1, rx=fixed(rxu), tx=fixed(txu)).hex(), t1, t4, "ERR ORIGIN")
    emit("ntp", packet(origin=t1, rx=fixed(rxu), tx=fixed(txu)).hex(), t1, fixed(t1u + 400_000_000), expect(pkt, t1, fixed(t1u + 400_000_000)))   # a very late reply
# ---- leap seconds: an independent model. TAI-UTC is 10 s plus the signed number of leap seconds whose midnight has passed; the inverse (TAI -> UTC) is found by
# search, not by the piecewise formula the C code uses. Scenarios: "leap" = the real table; "leapi" = one more insertion at 2027-01-01 (a leap indicator was seen on
# 2026-12-31); "leapd" = a deletion at 2027-07-01 (seen on 2027-06-30).
import calendar
LEAPS = []
off = 10
for line in open("/usr/share/zoneinfo/leapseconds"):
    if not line.startswith("Leap"): continue
    _, y, mon, d, hms, sign, stat = line.split()
    off += 1 if sign == "+" else -1
    LEAPS.append((int((dt.datetime(int(y), list(calendar.month_abbr).index(mon), int(d), tzinfo=UTC) + dt.timedelta(days=1)).timestamp()), off))
JAN27 = int(dt.datetime(2027, 1, 1, tzinfo=UTC).timestamp()); JUL27 = int(dt.datetime(2027, 7, 1, tzinfo=UTC).timestamp())
SCEN = {"leap": [], "leapi": [(JAN27, 38)], "leapd": [(JUL27, 36)]}
def leap_off(u, ev):
    o = 10
    for at, f in ev:
        if at <= u: o = f
    return o
def leap_t2u(T, ev):
    ts, frac = divmod(T, 1_000_000)
    for o in range(5, 60):                                         # ascending: where two answers exist (a deleted second) the later one is the real one
        if leap_off(ts - o, ev) == o: return (ts - o) * 1_000_000 + frac, 0
    prevs = [10] + [f for _, f in ev]
    for (at, f), prev in zip(ev, prevs):
        if prev < f and at + prev <= ts < at + f: return (at - 1) * 1_000_000 + 999_999, 1
    raise AssertionError(T)
for name, extra in SCEN.items():
    ev = LEAPS + extra
    probes = []
    for at, f in ev:
        for dsec in range(-4, 6):
            for frac in (0, 1, 999_999, 500_000): probes.append((at + dsec) * 1_000_000 + frac)
    probes += [rnd.randint(63_072_000, 4_100_000_000) * 1_000_000 + rnd.randint(0, 999_999) for _ in range(3000)]
    probes += [rnd.randint(1_700_000_000, 1_830_000_000) * 1_000_000 + rnd.randint(0, 999_999) for _ in range(2000)]
    for u in probes: emit(name + "_u2t", u, u + leap_off(u // 1_000_000, ev) * 1_000_000)
    for T in [leap_off(u // 1_000_000, ev) * 1_000_000 + u for u in probes] + [(at + base + k) * 1_000_000 + frac for (at, f), prev in zip(ev, [10] + [x for _, x in ev]) for base in (prev, f) for k in range(-3, 4) for frac in (0, 250_000, 999_999)]:
        u, inl = leap_t2u(T, ev); emit(name + "_t2u", T, u, inl)
out.close()
