#!/usr/bin/env python3
"""Build, sign and damage Caldera packages (.cap). Format and rules: kernel/pkg.h (the guest installer is user/pkg.c).
  capp.py genkey SEEDFILE                       a new Ed25519 signing seed (hex, mode 600); prints the public key to put in /ETC/PKG.KEY
  capp.py build OUT.cap NAME VERSION SEEDFILE [--caps gui,net] PATH=SOURCE...    sign a package holding the given files (PATH is the name inside the package)
  capp.py tamper IN.cap OUT.cap MODE            MODE: file (flip a byte inside the first file), manifest (flip a manifest byte), sig (flip a signature byte), truncate (drop the last byte), append (add a byte)
The signing seed must never be committed; keep it outside the repository."""
import hashlib, os, struct, sys
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives import serialization as S

def pub(k): return k.public_key().public_bytes(S.Encoding.Raw, S.PublicFormat.Raw).hex()
def load_key(path): return Ed25519PrivateKey.from_private_bytes(bytes.fromhex(open(path).read().strip()))

def build(out, name, version, seedfile, caps, files):
    k = load_key(seedfile)
    lines = ["caldera-package 1", "name " + name, "version " + str(version)]
    if caps: lines.append("caps " + caps)
    blobs = b""
    for path, src in files:
        data = open(src, "rb").read()
        lines.append("file %s %d %s" % (path, len(data), hashlib.sha256(data).hexdigest())); blobs += data
    manifest = ("\n".join(lines) + "\n").encode()
    with open(out, "wb") as f: f.write(b"CAPP" + struct.pack("<I", len(manifest)) + manifest + k.sign(manifest) + blobs)

def tamper(src, dst, mode):
    b = bytearray(open(src, "rb").read()); mlen = struct.unpack("<I", b[4:8])[0]
    first_file = 8 + mlen + 64
    if mode == "file": b[first_file + 3] ^= 0x40
    elif mode == "manifest":                                    # version 1 becomes version 2: still a well formed manifest, so only the signature can catch it
        i = bytes(b).index(b"version ") + 8; b[i] = ord("2") if b[i] == ord("1") else ord("1")
    elif mode == "sig": b[8 + mlen + 5] ^= 0x01
    elif mode == "truncate": b = b[:-1]
    elif mode == "append": b += b"x"
    else: raise SystemExit("unknown tamper mode " + mode)
    open(dst, "wb").write(bytes(b))

def main(a):
    if len(a) == 2 and a[0] == "genkey":
        seed = os.urandom(32); fd = os.open(a[1], os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "w") as f: f.write(seed.hex() + "\n")
        print(pub(Ed25519PrivateKey.from_private_bytes(seed))); return 0
    if len(a) >= 5 and a[0] == "build":
        out, name, version, seed = a[1:5]; rest = a[5:]; caps = ""
        if rest[:1] == ["--caps"]: caps = rest[1]; rest = rest[2:]
        build(out, name, int(version), seed, caps, [tuple(x.split("=", 1)) for x in rest]); return 0
    if len(a) == 4 and a[0] == "tamper": tamper(a[1], a[2], a[3]); return 0
    print(__doc__); return 2
if __name__ == "__main__": sys.exit(main(sys.argv[1:]))
