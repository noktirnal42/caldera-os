#!/usr/bin/env python3
"""Replays the deterministic Tether transcript printed by tests/tether_test.c ("kat" lines) with an independent Python implementation
(cryptography: X25519, Ed25519, HKDF, ChaCha20-Poly1305) and checks every byte of the wire format. usage: tether_check_kat.py OUTPUT"""
import hashlib, sys
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.kdf.hkdf import HKDF
from cryptography.hazmat.primitives import hashes, serialization as S
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305

def seed32(tag): return bytes((i * 37 + tag * 11 + 5) & 255 for i in range(32))
raw, pub = S.Encoding.Raw, S.PublicFormat.Raw
kat = {}
for l in open(sys.argv[1]):
    t = l.split()
    if t and t[0] == "kat": kat[t[1]] = bytes.fromhex(t[2])
ce = X25519PrivateKey.from_private_bytes(seed32(1)); se = X25519PrivateKey.from_private_bytes(seed32(2))
user = Ed25519PrivateKey.from_private_bytes(seed32(3)); host = Ed25519PrivateKey.from_private_bytes(seed32(4))

def frames(b):
    out = []; i = 0
    while i < len(b):
        n = int.from_bytes(b[i:i + 2], "big"); out.append(b[i:i + 2 + n]); i += 2 + n
    assert i == len(b); return out

c2s = frames(kat["c2s"]); s2c = frames(kat["s2c"])
ch = c2s[0][2:]; sh = s2c[0][2:]
assert ch == b"TETH\x01\x01" + ce.public_key().public_bytes(raw, pub)
assert sh[:70] == b"TETH\x01\x02" + se.public_key().public_bytes(raw, pub) + host.public_key().public_bytes(raw, pub)
h = hashlib.sha256(ch + sh[:70]).digest()
assert sh[70:] == host.sign(b"Tether v1 host\x00" + h)
shared = ce.exchange(X25519PublicKey.from_public_bytes(sh[6:38]))
okm = HKDF(algorithm=hashes.SHA256(), length=96, salt=h, info=b"tether v1 keys").derive(shared)
kc, ks, sid = okm[:32], okm[32:64], okm[64:]
assert sid == kat["session"]

def dec(key, ctr, fr):
    n = int.from_bytes(fr[:2], "big"); assert n == len(fr) - 2
    p = ChaCha20Poly1305(key).decrypt(bytes(4) + ctr.to_bytes(8, "big"), fr[2:], fr[:2]); return p[0], p[1:]

t, body = dec(kc, 0, c2s[1]); assert t == 3 and body[:32] == user.public_key().public_bytes(raw, pub)
assert body[32:] == user.sign(b"Tether v1 user\x00" + sid)
assert dec(ks, 0, s2c[1]) == (4, b"")
def mlen(side, i): return 1 + ((i * 211 + side * 97) % 1023)
def mfill(side, i, n): return bytes((k * 7 + i * 13 + side * 101 + 3) & 255 for k in range(n))
cd = c2s[2:]; sd = s2c[2:]
for i in range(3):
    assert dec(kc, 1 + i, cd[i]) == (0x10, mfill(0, i, mlen(0, i)))
    assert dec(ks, 1 + i, sd[i]) == (0x10, mfill(1, i, mlen(1, i)))
assert dec(kc, 4, cd[3]) == (0x11, b"") and len(cd) == 4 and len(sd) == 3
print("tether wire format matches an independent Python implementation:", len(c2s) + len(s2c), "frames decrypted, signatures and keys re-derived")
