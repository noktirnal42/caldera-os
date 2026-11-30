#!/usr/bin/env python3
"""Build a trust-anchor file (records of u32 big-endian length + DER) from PEM bundles, for /ETC/TRUST.BIN (kernel/x509.h).
usage: make-trust.py OUT.bin BUNDLE.pem [BUNDLE.pem ...] [--only SUBSTRING]...   (--only keeps certificates whose subject contains a substring)
The Mozilla roots in Python's certifi package are a fine source:  make-trust.py trust.bin "$(python3 -c 'import certifi;print(certifi.where())')" """
import base64, re, struct, sys
from cryptography import x509
args = sys.argv[1:]; out = args.pop(0); only = []; files = []
while args:
    a = args.pop(0)
    if a == "--only": only.append(args.pop(0))
    else: files.append(a)
n = 0
with open(out, "wb") as f:
    for p in files:
        for pem in re.findall(r"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----", open(p).read(), re.S):
            der = base64.b64decode("".join(pem.splitlines()[1:-1])); c = x509.load_der_x509_certificate(der)
            if only and not any(o in c.subject.rfc4514_string() for o in only): continue
            f.write(struct.pack(">I", len(der)) + der); n += 1
print(f"{n} certificates written to {out}")
