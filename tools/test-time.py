#!/usr/bin/env python3
"""Host side of tools/test-time.sh.  prep DIR  -> writes DIR/ztest.txt, DIR/ntp.keys, DIR/keys.json
                                     serve DIR -> runs the NTP test servers (see PORTS) until killed
                                     verify DIR LOG -> checks what the guest printed against Python (zoneinfo, hashlib semantics are in the guest's own refusals)
Servers (UDP, 127.0.0.1 -> reachable from the guest as 10.0.2.2):
  12330 plain, real time                  12310 key 7 (SHA-256), +100 ms        12311 key 7, +400 ms         12312 signs with the WRONG key
  12313 answers a signed request with an UNSIGNED reply   12314 crypto-NAK       12315 flips a bit after signing   12316 signed reply to a DIFFERENT request (replay)
  12317 ignores requests that carry no MAC (real time)    12318 key 9 (SHA-512)  12319 key 10 (SHA-384)
  12320 mirrors the client's clock, leap indicator 1, unauthenticated   12321 mirror, key 7, leap indicator 1   12322 mirror, key 7, leap indicator 0"""
import hashlib, json, os, random, re, socket, struct, sys, threading, time, datetime as dt, zoneinfo
NTP0 = 2208988800
ALG = {"SHA256": hashlib.sha256, "SHA384": hashlib.sha384, "SHA512": hashlib.sha512}
def fixed(t): s = int(t); return ((s + NTP0) << 32) | int((t - s) * (1 << 32))
def unfixed(x): return (x >> 32) - NTP0 + (x & 0xFFFFFFFF) / (1 << 32)

def prep(d):
    os.makedirs(d, exist_ok=True); rnd = random.SystemRandom()
    keys = {7: ("SHA256", rnd.randbytes(32)), 9: ("SHA512", rnd.randbytes(64)), 10: ("SHA384", rnd.randbytes(48)), 11: ("SHA256", rnd.randbytes(32))}
    with open(os.path.join(d, "ntp.keys"), "w") as f:
        f.write("# test keys, made fresh for each run\n")
        for k, (alg, key) in keys.items():
            if k != 11: f.write(f"{k} {alg} HEX:{key.hex()}\n")
        f.write("8 MD5 an-old-weak-md5-secret\n12 SHA256 tooshort\n")
    json.dump({str(k): [a, key.hex()] for k, (a, key) in keys.items()}, open(os.path.join(d, "keys.json"), "w"))
    zones = ["America/New_York", "America/Chicago", "America/St_Johns", "America/Sao_Paulo", "America/Santiago", "America/Phoenix", "America/Nuuk", "Europe/London", "Europe/Dublin", "Europe/Paris", "Europe/Moscow",
             "Africa/Casablanca", "Africa/Windhoek", "Asia/Kolkata", "Asia/Kathmandu", "Asia/Tehran", "Asia/Tokyo", "Australia/Sydney", "Australia/Lord_Howe", "Pacific/Auckland", "Pacific/Chatham", "Pacific/Kiritimati", "Pacific/Honolulu", "Antarctica/Troll"]
    lines = []; U = dt.timezone.utc
    for z in zones:
        zi = zoneinfo.ZoneInfo(z)
        for ts in ("2026-01-15 12:00:00", "2026-07-15 12:00:00", "2031-03-09 06:30:00", "2050-12-31 23:59:59", "2099-06-01 00:00:00"):
            lines.append((z, int(dt.datetime.fromisoformat(ts).replace(tzinfo=U).timestamp())))
    # the instants either side of a few real transitions in 2027 (found by scanning Python's own answers)
    for z in ("America/New_York", "Europe/London", "Australia/Lord_Howe", "America/St_Johns", "Pacific/Chatham", "Africa/Casablanca", "America/Santiago", "Asia/Tehran"):
        zi = zoneinfo.ZoneInfo(z); t = int(dt.datetime(2027, 1, 1, tzinfo=U).timestamp()); prev = dt.datetime.fromtimestamp(t, zi).utcoffset(); found = 0
        while t < int(dt.datetime(2028, 1, 1, tzinfo=U).timestamp()) and found < 2:
            n = t + 3600; cur = dt.datetime.fromtimestamp(n, zi).utcoffset()
            if cur != prev:
                a, b = t, n
                while b - a > 1:
                    m = (a + b) // 2
                    if dt.datetime.fromtimestamp(m, zi).utcoffset() == prev: a = m
                    else: b = m
                lines += [(z, b - 1), (z, b)]; found += 1; prev = cur
            t = n
    open(os.path.join(d, "ztest.txt"), "w").write("".join(f"{z} {t}\n" for z, t in lines))
    print(f"prepared {len(lines)} zone lookups and {len(keys)} keys")

def reply(req48, now, li=0, origin=None, stratum=2, skew=0.0):
    t1 = struct.unpack(">Q", req48[40:48])[0]
    return struct.pack(">BBbb", (li << 6) | (4 << 3) | 4, stratum, 6, -20) + bytes(4) * 2 + b"LOCL" + bytes(8) + struct.pack(">QQQ", t1 if origin is None else origin, fixed(now + skew), fixed(now + skew + 0.0002))
def serve(d):
    keys = {int(k): (a, bytes.fromhex(v)) for k, (a, v) in json.load(open(os.path.join(d, "keys.json"))).items()}
    def mac(kid, alg_name, key, data): return struct.pack(">I", kid) + ALG[alg_name](key + data).digest()
    def verify(data, kid):
        alg, key = keys[kid]; dl = ALG[alg]().digest_size
        return len(data) == 52 + dl and data[48:52] == struct.pack(">I", kid) and data[52:] == ALG[alg](key + data[:48]).digest()
    def handler(port):
        def h(data):
            now = time.time(); req = data[:48]
            if len(data) < 48: return None
            signed = lambda kid, **kw: (lambda r: r + mac(kid, *keys[kid], r))(reply(req, now, **kw))
            mirror_now = unfixed(struct.unpack(">Q", req[40:48])[0]) + 0.002                      # the client's own clock plus 2 ms
            if port == 12330: return reply(req, now)
            if port in (12310, 12311):
                if not verify(data, 7): return None
                return signed(7, skew=0.100 if port == 12310 else 0.400)
            if port == 12312:
                if not verify(data, 7): return None
                r = reply(req, now, skew=0.1); return r + mac(7, *keys[11], r)
            if port == 12313:
                return reply(req, now) if verify(data, 7) else None
            if port == 12314:
                return reply(req, now) + b"\0\0\0\0" if verify(data, 7) else None
            if port == 12315:
                if not verify(data, 7): return None
                r = bytearray(signed(7, skew=0.1)); r[1] ^= 1; return bytes(r)
            if port == 12316:
                if not verify(data, 7): return None
                return (lambda r: r + mac(7, *keys[7], r))(reply(req, now, origin=struct.unpack(">Q", req[40:48])[0] ^ 0x5555000000000000))
            if port == 12317:
                return signed(7) if verify(data, 7) else None
            if port == 12318: return signed(9) if verify(data, 9) else None
            if port == 12319: return signed(10) if verify(data, 10) else None
            if port == 12320: return reply(req, mirror_now, li=1)
            if port in (12321, 12322):
                if not verify(data, 7): return None
                return (lambda r: r + mac(7, *keys[7], r))(reply(req, mirror_now, li=1 if port == 12321 else 0))
            return None
        return h
    def run(port):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", port)); h = handler(port)
        while True:
            data, a = s.recvfrom(512)
            try: out = h(data)
            except Exception as e: print("server error", port, e, flush=True); out = None
            if out: s.sendto(out, a)
    for port in (12330, 12310, 12311, 12312, 12313, 12314, 12315, 12316, 12317, 12318, 12319, 12320, 12321, 12322): threading.Thread(target=run, args=(port,), daemon=True).start()
    print("ready", flush=True); time.sleep(100000)

def verify_log(d, log):
    text = open(log, errors="replace").read().replace("\r", "")
    bad = 0
    def ok(c, m):
        nonlocal bad
        print(("ok:   " if c else "FAIL: ") + m); bad += (not c)
    n = 0
    for m in re.finditer(r"^init: ztest (\S+) (-?\d+) => (.*)$", text, re.M):
        z, t, out = m.group(1), int(m.group(2)), m.group(3)
        d_ = dt.datetime.fromtimestamp(t, zoneinfo.ZoneInfo(z)); off = int(d_.utcoffset().total_seconds()); a = abs(off)
        want = f"{d_:%Y-%m-%d %H:%M:%S} {d_.tzname()} (UTC{'-' if off < 0 else '+'}{a // 3600:02d}:{a % 3600 // 60:02d}{', daylight saving time' if d_.dst() else ''})"
        if out.strip() != want: print(f"FAIL: {z} @{t}: guest said {out.strip()!r}, Python says {want!r}"); bad += 1
        n += 1
    want_n = len(open(os.path.join(d, "ztest.txt")).read().splitlines())
    ok(n == want_n and n > 100, f"all {want_n} zone lookups ran in the guest (kernel TZif/POSIX-rule code, files from the FAT disk) and match Python's zoneinfo exactly ({n} compared)")
    ok("init: time ok" in text, "every in-guest check passed (zones refused/accepted, slewing, stepping, authentication, leap second)")
    ok("FAILED" not in text, "no FAILED lines")
    m = re.search(r"init: slew over (\d+) ms: clock gained (-?\d+) us, debt fell by (-?\d+) us", text); ok(bool(m), "the slew measurement was printed")
    if m: print(f"      (over {m.group(1)} ms the clock gained {m.group(2)} us; 500 ppm would be {int(m.group(1)) * 500 // 1000} us)")
    m = re.search(r"init: leap second: samples=(\d+) inside=(\d+)", text); ok(bool(m) and int(m.group(2)) >= 3, "the guest sampled inside the leap second: " + (m.group(0) if m else "no line"))
    m = re.search(r"init: date showed 23:59:59=(\d)+ 23:59:60=(\d)", text); ok(bool(m) and m.group(2) == "1", "the date program printed 23:59:60 during the leap second: " + (m.group(0) if m else "no line"))
    m = re.search(r"init: final unix=(\d+)", text); tb = [l for l in text.split("\n") if "compositor: top bar:" in l and " IST  LIVE" in l]
    if m and tb:
        u = int(m.group(1)); want = {f"{dt.datetime.fromtimestamp(u + 19800 + k * 60, dt.timezone.utc):%H:%M}" for k in range(-1, 5)}; got = re.search(r"(\d\d:\d\d) IST  LIVE", tb[0]).group(1)
        ok(got in want, f"the desktop top bar shows the local time in the system zone: {tb[0].split('top bar: ')[1]!r} (UTC+5:30, clock at unix {u} when the tests ended)")
    else: ok(False, "the desktop top bar was never logged with the Kolkata zone")
    print("time test " + ("FAILED" if bad else "passed")); return 1 if bad else 0

if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "prep": prep(sys.argv[2])
    elif cmd == "serve": serve(sys.argv[2])
    elif cmd == "verify": sys.exit(verify_log(sys.argv[2], sys.argv[3]))
