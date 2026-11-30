#!/usr/bin/env python3
"""Vectors for tests/ntpauth_test.c, made with Python's hashlib following RFC 5905 section 7.3 (MAC = key id || H(key || NTP header)) and an independent
implementation of the acceptance rules. Lines:
  key FILEHEX WANTID OK ALG KEYHEX | key FILEHEX WANTID ERR NOTFOUND|WEAK|BAD      the key file parser
  sign ALG KEYHEX KEYID REQUEST48HEX FULLHEX                                        the request the client must send
  mac ALG KEYHEX KEYID DATAGRAMHEX T1 T4 OK OFFSET DELAY LEAP | ... ERR NAME         a reply and the verdict
usage: gen_ntpauth_vectors.py OUTFILE"""
import datetime as dt, hashlib, hmac, random, struct, sys
out = open(sys.argv[1], "w"); rnd = random.Random(23)
def emit(*a): out.write(" ".join(str(x) for x in a) + "\n")
NTP0 = 2208988800; UTC = dt.timezone.utc
def fixed(us): s, f = divmod(us, 1_000_000); return ((s + NTP0) << 32) | (f * (1 << 32) // 1_000_000)
def from_fixed(x):
    s = (x >> 32) - NTP0
    if s < 1704067200: s += 1 << 32
    return s * 1_000_000 + ((x & 0xFFFFFFFF) * 1_000_000 >> 32)
def packet(li=0, vn=4, mode=4, stratum=2, origin=0, rx=0, tx=0):
    return struct.pack(">BBbb", (li << 6) | (vn << 3) | mode, stratum, 6, -20) + bytes(4) * 2 + b"GPS\0" + bytes(8) + struct.pack(">QQQ", origin, rx, tx)
def content(pkt, t1, t4):                                       # the SNTP content rules, as in gen_clock_vectors.py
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
    return f"OK {int(((T2 - T1) + (T3 - T4)) / 2)} {max(delay, 0)} {li}"
ALGS = {1: hashlib.sha256, 2: hashlib.sha384, 3: hashlib.sha512}
def mac(alg, key, kid, pkt48): return struct.pack(">I", kid) + ALGS[alg](key + pkt48).digest()
def judge(alg, key, kid, data, t1, t4):
    dl = ALGS[alg]().digest_size
    if len(data) < 48: return "ERR SHORT"
    if len(data) == 52 and data[48:52] == b"\0\0\0\0": return "ERR NAK"
    if len(data) != 52 + dl: return "ERR AUTH"
    good = struct.unpack(">I", data[48:52])[0] == kid and hmac.compare_digest(ALGS[alg](key + data[:48]).digest(), data[52:])
    if not good: return "ERR AUTH"
    return content(data[:48], t1, t4)

# ---- the key file parser ----
def keyfile(lines): return ("\n".join(lines) + "\n").encode()
K = lambda n: bytes(rnd.randrange(256) for _ in range(n))
cases = []
for alg_name, alg in (("SHA256", 1), ("sha384", 2), ("Sha512", 3)):
    for n in (16, 20, 32, 48, 64):
        key = K(n); kid = rnd.randint(1, 4294967295)
        cases.append((keyfile(["# a comment", "", f"7 SHA256 HEX:{K(32).hex()}", f"{kid} {alg_name} HEX:{key.hex()}", "   # indented comment", f"99999 MD5 secret"]), kid, ("OK", alg, key)))
ascii_key = "correct-horse-battery-staple"
cases.append((keyfile([f"5 SHA256 {ascii_key}"]), 5, ("OK", 1, ascii_key.encode())))
cases.append((b"3 SHA256 HEX:" + K(32).hex().upper().encode() + b"\r\n", 3, None))              # CRLF line ends and uppercase hex
cases.append((keyfile(["1 SHA256 " + "a" * 64]), 1, ("OK", 1, b"a" * 64)))
cases.append((keyfile(["1 SHA256 " + "a" * 65]), 1, ("ERR", "BAD")))                                # key longer than 64 bytes
cases.append((keyfile(["1 SHA256 short-key"]), 1, ("ERR", "WEAK")))                                  # under 128 bits
cases.append((keyfile(["1 SHA256 HEX:" + "ab" * 15]), 1, ("ERR", "WEAK")))
cases.append((keyfile(["1 MD5 " + "x" * 20]), 1, ("ERR", "WEAK"))); cases.append((keyfile(["1 SHA1 HEX:" + "ab" * 20]), 1, ("ERR", "WEAK"))); cases.append((keyfile(["1 M " + "x" * 20]), 1, ("ERR", "WEAK")))
cases.append((keyfile(["1 AES128 " + "x" * 20]), 1, ("ERR", "BAD")))                                 # unknown type
cases.append((keyfile(["2 SHA256 " + "x" * 20]), 1, ("ERR", "NOTFOUND"))); cases.append((b"", 1, ("ERR", "NOTFOUND"))); cases.append((keyfile(["# only a comment"]), 1, ("ERR", "NOTFOUND")))
cases.append((keyfile(["1 SHA256 " + "x" * 20, "1 SHA256 " + "y" * 20]), 1, ("ERR", "BAD")))        # the same id twice
cases.append((keyfile(["1 SHA256"]), 1, ("ERR", "BAD"))); cases.append((keyfile(["abc SHA256 " + "x" * 20]), 1, ("ERR", "BAD"))); cases.append((keyfile(["99999999999 SHA256 " + "x" * 20]), 1, ("ERR", "BAD")))
cases.append((keyfile(["4294967296 SHA256 " + "x" * 20]), 4294967296 % 4294967296, ("ERR", "BAD"))); cases.append((keyfile(["4294967295 SHA256 " + "x" * 20]), 4294967295, ("OK", 1, b"x" * 20)))
cases.append((keyfile(["68719476736 SHA256 " + "x" * 20]), 1, ("ERR", "BAD")))
cases.append((keyfile(["1 SHA256 HEX:zz" + "00" * 15]), 1, ("ERR", "BAD"))); cases.append((keyfile(["1 SHA256 HEX:abc"]), 1, ("ERR", "BAD")))
cases.append((keyfile(["1 SHA256 " + "x" * 20 + " extra"]), 1, ("ERR", "BAD")))                   # junk after the key
cases.append((keyfile(["2 SHA256 " + "x" * 20, "garbage line"]), 1, ("ERR", "BAD")))                 # a malformed line anywhere is refused
cases.append((keyfile(["1 SHA256 " + "x" * 20 + " # trailing comment"]), 1, ("OK", 1, b"x" * 20)))
cases.append((keyfile(["\t1\tSHA256\t" + "x" * 20]), 1, ("OK", 1, b"x" * 20)))
for text, wid, exp in cases:
    if exp is None: exp = ("OK", 1, bytes.fromhex(text.split(b"HEX:")[1].strip().decode()))
    emit("key", text.hex() or "00", wid, *( ["OK", exp[1], exp[2].hex()] if exp[0] == "OK" else ["ERR", exp[1]] ))

# ---- requests and replies ----
base = int(dt.datetime(2026, 11, 30, 14, 37, 12, tzinfo=UTC).timestamp()) * 1_000_000
for alg in (1, 2, 3):
    for _ in range(40):
        key = K(rnd.choice([16, 32, 64])); kid = rnd.randint(1, 4294967295)
        t1u = base + rnd.randint(0, 10**9); t1 = fixed(t1u) | rnd.randint(0, 0xFFFF)
        req = packet(mode=3, origin=0, rx=0, tx=t1)[:40] + struct.pack(">Q", t1)
        emit("sign", alg, key.hex(), kid, req.hex(), (req + mac(alg, key, kid, req)).hex())
        skew = rnd.choice([0, 1_500_000, -2_300_000, 86_400_000_000, rnd.randint(-10**11, 10**11)]); rtt = rnd.randint(1_000, 400_000); proc = rnd.randint(0, 5_000)
        rxu = t1u + skew + rtt // 2; txu = rxu + proc; t4 = fixed(t1u + rtt + proc)
        pkt = packet(li=rnd.choice([0, 0, 1, 2]), origin=t1, rx=fixed(rxu), tx=fixed(txu)); good = pkt + mac(alg, key, kid, pkt)
        def row(data, k=key, i=kid, a=alg, t=t1, tt=t4): emit("mac", a, k.hex(), i, data.hex(), t, tt, judge(a, k, i, data, t, tt))
        row(good)
        for variant in range(10):                                                                         # a flipped bit anywhere in the datagram
            b = bytearray(good); b[rnd.randrange(len(b)) if variant % 2 else rnd.choice([0, 1, 24, 40, 47, 48, 51, 52, len(b) - 1])] ^= 1 << rnd.randrange(8); row(bytes(b))
        row(pkt)                                                                                          # the MAC stripped
        row(good[:-1]); row(good[:51]); row(good + b"\0" * 4); row(good + K(20))                          # truncated, cut at the key id, extension fields
        row(pkt + struct.pack(">I", 0)); row(pkt + b"\0" * 4 + b"\0" * (len(good) - 52))                  # a crypto-NAK (key id 0, nothing else); and key id 0 with a full-length zero MAC
        row(pkt + struct.pack(">I", kid ^ 1) + ALGS[alg](key + pkt).digest())                             # a valid digest under another key id
        row(pkt + mac(alg, K(len(key)), kid, pkt)); row(pkt + mac(alg, key + b"\0", kid, pkt))            # the digest of another key; of a key one byte longer
        row(pkt + struct.pack(">I", kid) + ALGS[alg](pkt + key).digest())                                 # the digest with the key AFTER the packet
        for other in (1, 2, 3):
            if other != alg: row(pkt + mac(other, key, kid, pkt))                                          # a digest from a different algorithm
        for bad in (dict(stratum=0), dict(li=3), dict(mode=5), dict(vn=2), dict(origin=t1 ^ 1), dict(rx=0)):   # correctly signed but with unacceptable content
            args = dict(origin=t1, rx=fixed(rxu), tx=fixed(txu)); args.update(bad); p2 = packet(**args); row(p2 + mac(alg, key, kid, p2))
out.close()
