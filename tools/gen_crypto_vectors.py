#!/usr/bin/env python3
"""Generate independent test vectors for kernel/crypto/ecdsa.c (ECDSA P-256/P-384, RSA PKCS#1 v1.5 and PSS) and SHA-384 with Python's
cryptography package, including tampered cases that must fail. usage: gen_crypto_vectors.py OUTFILE"""
import hashlib, os, sys
from cryptography.hazmat.primitives.asymmetric import ec, rsa, padding, utils
from cryptography.hazmat.primitives import hashes, serialization as S
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature

out = open(sys.argv[1], "w")
def emit(*f): out.write(" ".join(str(x) for x in f) + "\n")
def flip(b, i): b = bytearray(b); b[i % len(b)] ^= 1 << (i % 8); return bytes(b)
H = {"sha256": (hashes.SHA256(), hashlib.sha256), "sha384": (hashes.SHA384(), hashlib.sha384)}
for n in (0, 1, 55, 56, 111, 112, 113, 127, 128, 129, 300):
    m = bytes((i * 7 + 3) & 255 for i in range(n)); emit("sha384", m.hex() or "-", hashlib.sha384(m).hexdigest())
for cname, curve, size in (("p256", ec.SECP256R1(), 32), ("p384", ec.SECP384R1(), 48)):
    order = {"p256": 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551, "p384": 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFC7634D81F4372DDF581A0DB248B0A77AECEC196ACCC52973}[cname]
    for it in range(14):
        key = ec.generate_private_key(curve); pub = key.public_key().public_bytes(S.Encoding.X962, S.PublicFormat.UncompressedPoint)
        hname = "sha256" if it % 2 == 0 else "sha384"; hobj, hfn = H[hname]
        msg = os.urandom(10 + it * 13); digest = hfn(msg).digest()
        r, s = decode_dss_signature(key.sign(msg, ec.ECDSA(hobj)))
        rb, sb = r.to_bytes(size, "big"), s.to_bytes(size, "big")
        emit("ecdsa", cname, pub.hex(), digest.hex(), rb.hex(), sb.hex(), 1)
        emit("ecdsa", cname, pub.hex(), flip(digest, it).hex(), rb.hex(), sb.hex(), 0)
        emit("ecdsa", cname, pub.hex(), digest.hex(), flip(rb, it + 3).hex(), sb.hex(), 0)
        emit("ecdsa", cname, pub.hex(), digest.hex(), rb.hex(), flip(sb, it + 5).hex(), 0)
        emit("ecdsa", cname, flip(pub, it + 9 + 8 * (it % 3)).hex() if it % 5 else pub[:-1].hex(), digest.hex(), rb.hex(), sb.hex(), 0)
        emit("ecdsa", cname, pub.hex(), digest.hex(), (0).to_bytes(size, "big").hex(), sb.hex(), 0)      # r = 0
        emit("ecdsa", cname, pub.hex(), digest.hex(), rb.hex(), order.to_bytes(size, "big").hex(), 0)                              # s = n
        yv = int.from_bytes(pub[1 + size:], "big"); emit("ecdsa", cname, (pub[:1 + size] + (yv + 1).to_bytes(size, "big")).hex(), digest.hex(), rb.hex(), sb.hex(), 0)   # a point NOT on the curve
        emit("ecdsa", cname, (b"\x02" + pub[1:1 + size]).hex(), digest.hex(), rb.hex(), sb.hex(), 0)                                                                     # compressed form is not accepted
        emit("ecdsa", cname, pub.hex(), digest.hex(), rb.hex(), (order - s).to_bytes(size, "big").hex(), 1)      # ECDSA malleability: (r, n-s) verifies too
    key = ec.generate_private_key(curve); pub = key.public_key().public_bytes(S.Encoding.X962, S.PublicFormat.UncompressedPoint)
    msg = b"malleable"; digest = hashlib.sha256(msg).digest(); r, s = decode_dss_signature(key.sign(msg, ec.ECDSA(hashes.SHA256())))
    emit("ecdsa", cname, pub.hex(), digest.hex(), r.to_bytes(size, "big").hex(), (order - s).to_bytes(size, "big").hex(), 1)
for bits in (2048, 3072, 4096):
    for it in range(2 if bits < 4096 else 1):
        key = rsa.generate_private_key(65537, bits); nums = key.public_key().public_numbers()
        nb, eb = nums.n.to_bytes(bits // 8, "big"), nums.e.to_bytes(3, "big")
        for hname in ("sha256", "sha384"):
            hobj, hfn = H[hname]; msg = os.urandom(40 + it); digest = hfn(msg).digest()
            s1 = key.sign(msg, padding.PKCS1v15(), hobj); s2 = key.sign(msg, padding.PSS(padding.MGF1(hobj), hobj.digest_size), hobj)
            for kind, sig in (("pkcs1", s1), ("pss", s2)):
                emit("rsa", kind, hname, nb.hex(), eb.hex(), digest.hex(), sig.hex(), 1)
                emit("rsa", kind, hname, nb.hex(), eb.hex(), flip(digest, it).hex(), sig.hex(), 0)
                emit("rsa", kind, hname, nb.hex(), eb.hex(), digest.hex(), flip(sig, it + 100).hex(), 0)
                emit("rsa", kind, hname, nb.hex(), eb.hex(), digest.hex(), (sig[1:] + b"\0").hex(), 0)
            emit("rsa", "pkcs1", hname, nb.hex(), eb.hex(), digest.hex(), s2.hex(), 0)        # a PSS signature is not a PKCS#1 one
            emit("rsa", "pss", hname, nb.hex(), eb.hex(), digest.hex(), s1.hex(), 0)
# crafted RSA-PSS encodings (raw RSA with the private exponent) and out-of-range signatures
import hashlib as _h
def mgf1(seed, n, hf):
    o = b""; c = 0
    while len(o) < n: o += hf(seed + c.to_bytes(4, "big")).digest(); c += 1
    return o[:n]
def pss_raw(key, msg, salt_len, junk_ps=False, no_sep=False, trailer=0xBC):
    nums = key.private_numbers(); n = nums.public_numbers.n; d = nums.d; k = (n.bit_length() + 7) // 8; embits = n.bit_length() - 1; emlen = (embits + 7) // 8
    mh = _h.sha256(msg).digest(); salt = os.urandom(salt_len)
    h = _h.sha256(b"\0" * 8 + mh + salt).digest()
    ps = bytearray(emlen - 32 - salt_len - 2)
    if junk_ps and ps: ps[len(ps) // 2] = 1
    db = bytes(ps) + (b"\x00" if no_sep else b"\x01") + salt
    masked = bytearray(x ^ y for x, y in zip(db, mgf1(h, len(db), _h.sha256)))
    masked[0] &= 0xFF >> (8 * emlen - embits)
    em = bytes(masked) + h + bytes([trailer])
    return pow(int.from_bytes(em, "big"), d, n).to_bytes(k, "big"), mh
key = rsa.generate_private_key(65537, 2048); nums = key.public_key().public_numbers(); nb, eb = nums.n.to_bytes(256, "big"), nums.e.to_bytes(3, "big")
for desc, kw, sl, want in (("valid", {}, 32, 1), ("junk padding", dict(junk_ps=True), 32, 0), ("no separator", dict(no_sep=True), 32, 0), ("bad trailer", dict(trailer=0xBD), 32, 0), ("salt 20", {}, 20, 0), ("salt 0", {}, 0, 0)):
    sig, mh = pss_raw(key, b"crafted " + desc.encode(), sl, **kw)
    emit("rsa", "pss", "sha256", nb.hex(), eb.hex(), _h.sha256(b"crafted " + desc.encode()).hexdigest(), sig.hex(), want)
while True:
    key = rsa.generate_private_key(65537, 2048); nums = key.public_key().public_numbers()
    if nums.n >> 2040 < 0xA0: break
nb, eb = nums.n.to_bytes(256, "big"), nums.e.to_bytes(3, "big"); msg = b"range"; sig = key.sign(msg, padding.PKCS1v15(), hashes.SHA256()); sv = int.from_bytes(sig, "big")
if sv + nums.n < (1 << 2048): emit("rsa", "pkcs1", "sha256", nb.hex(), eb.hex(), _h.sha256(msg).hexdigest(), (sv + nums.n).to_bytes(256, "big").hex(), 0)
emit("rsa", "pkcs1", "sha256", nb.hex(), eb.hex(), _h.sha256(msg).hexdigest(), sig.hex(), 1)
out.close()
