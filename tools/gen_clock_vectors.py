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
out.close()
