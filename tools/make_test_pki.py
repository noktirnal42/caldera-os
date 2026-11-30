#!/usr/bin/env python3
"""Make a throw-away PKI for the HTTPS end-to-end test: DIR/good.{chain.pem,key.pem} (a server certificate for ec.test under a root),
DIR/evil.* (the same name under a different root), DIR/trust.bin (only the good root, in the /ETC/TRUST.BIN format). usage: make_test_pki.py DIR"""
import datetime as dt, os, struct, sys
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes, serialization as S
from cryptography.hazmat.primitives.asymmetric import ec
d = sys.argv[1]; os.makedirs(d, exist_ok=True)
D = lambda y: dt.datetime(y, 1, 1, tzinfo=dt.timezone.utc)
nm = lambda cn: x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn)])
def mk(subj, key, iss, ikey, ca, san=None, na=2040):
    b = x509.CertificateBuilder().subject_name(nm(subj)).issuer_name(iss).public_key(key.public_key()).serial_number(x509.random_serial_number()).not_valid_before(D(2020)).not_valid_after(D(na))
    b = b.add_extension(x509.BasicConstraints(ca, 0 if ca else None), True)
    if ca: b = b.add_extension(x509.KeyUsage(False, False, False, False, False, True, True, False, False), True)
    if san: b = b.add_extension(x509.SubjectAlternativeName([x509.DNSName(s) for s in san]), False)
    return b.sign(ikey, hashes.SHA256())
for tag in ("good", "evil"):
    rk, lk = ec.generate_private_key(ec.SECP256R1()), ec.generate_private_key(ec.SECP256R1())
    root = mk(f"Caldera Test Root ({tag})", rk, nm(f"Caldera Test Root ({tag})"), rk, True); leaf = mk("ec.test", lk, root.subject, rk, False, ["ec.test"])
    open(f"{d}/{tag}.chain.pem", "wb").write(leaf.public_bytes(S.Encoding.PEM)); open(f"{d}/{tag}.key.pem", "wb").write(lk.private_bytes(S.Encoding.PEM, S.PrivateFormat.PKCS8, S.NoEncryption()))
    if tag == "good":
        der = root.public_bytes(S.Encoding.DER); open(f"{d}/trust.bin", "wb").write(struct.pack(">I", len(der)) + der)
        good_root, good_rk = root, rk
sl = ec.generate_private_key(ec.SECP256R1())                         # a certificate under the GOOD root that expired in 2025
stale = mk("ec.test", sl, good_root.subject, good_rk, False, ["ec.test"], na=2025)
open(f"{d}/stale.chain.pem", "wb").write(stale.public_bytes(S.Encoding.PEM)); open(f"{d}/stale.key.pem", "wb").write(sl.private_bytes(S.Encoding.PEM, S.PrivateFormat.PKCS8, S.NoEncryption()))
open(f"{d}/hello.txt", "w").write("Hello over TLS 1.3 from the Caldera test server\n")
open(f"{d}/big.bin", "wb").write(bytes((i * 7 + (i >> 8)) & 255 for i in range(200000)))
