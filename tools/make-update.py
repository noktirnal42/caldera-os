#!/usr/bin/env python3
"""Build a signed Caldera Update release directory.

  make-update.py genkey SEEDFILE          create a new Ed25519 signing key (hex seed, mode 600); prints the public key to install as /ETC/UPDATE.KEY
  make-update.py pubkey SEEDFILE          print the public key (64 hex digits)
  make-update.py build OUTDIR VERSION SERIAL CHANNEL --key SEEDFILE [--replace GUESTPATH=HOSTFILE]... [--kernel KERNEL.BIN] [--loader BOOTAA64.EFI] [--trust PUBHEX]... [--revoke PUBHEX]... [--negative-tests --other-key SEEDFILE2]

OUTDIR/manifest.txt          the signed manifest (docs/UPDATES.md); OUTDIR/files/<guestpath> every file in it
With --negative-tests it also writes manifest-bad.txt (valid signature, wrong digest for the first file), manifest-forged.txt (signed with the
other key) and manifest-unsigned.txt. The private seed must never be committed; keep it outside the repository."""
import hashlib, os, sys
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives import serialization as S

def load(path): return Ed25519PrivateKey.from_private_bytes(bytes.fromhex(open(path).read().strip()))
def pub(key): return key.public_key().public_bytes(S.Encoding.Raw, S.PublicFormat.Raw).hex()

def main(argv):
    if len(argv) < 3: print(__doc__); return 2
    if argv[1] == "genkey":
        seed = os.urandom(32); fd = os.open(argv[2], os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "w") as f: f.write(seed.hex() + "\n")
        print(pub(Ed25519PrivateKey.from_private_bytes(seed))); return 0
    if argv[1] == "pubkey": print(pub(load(argv[2]))); return 0
    if argv[1] != "build" or len(argv) < 7: print(__doc__); return 2
    out, version, serial, channel = argv[2], argv[3], int(argv[4]), argv[5]
    items = []; key = other = None; negative = False; trusts = []; revokes = []; kernel = None; loader = None
    i = 6
    while i < len(argv):
        if argv[i] == "--replace": g, h = argv[i + 1].split("=", 1); items.append((g, open(h, "rb").read())); i += 2
        elif argv[i] == "--key": key = load(argv[i + 1]); i += 2
        elif argv[i] == "--other-key": other = load(argv[i + 1]); i += 2
        elif argv[i] == "--kernel": kernel = open(argv[i + 1], "rb").read(); i += 2
        elif argv[i] == "--loader": loader = open(argv[i + 1], "rb").read(); i += 2
        elif argv[i] == "--trust": trusts.append(argv[i + 1]); i += 2
        elif argv[i] == "--revoke": revokes.append(argv[i + 1]); i += 2
        elif argv[i] == "--negative-tests": negative = True; i += 1
        else: print("bad option", argv[i]); return 2
    if key is None: print("--key is required"); return 2
    if negative and other is None: print("--negative-tests needs --other-key"); return 2
    os.makedirs(out, exist_ok=True)
    def body(break_first):
        lines = ["caldera-manifest 1", f"channel {channel}", f"serial {serial}", f"version {version}"]
        if kernel is not None: lines.append(f"kernel {len(kernel)} {hashlib.sha256(kernel).hexdigest()}")
        if loader is not None: lines.append(f"loader {len(loader)} {hashlib.sha256(loader).hexdigest()}")
        lines += [f"trust {k}" for k in trusts] + [f"revoke {k}" for k in revokes]
        for n, (g, data) in enumerate(items):
            digest = hashlib.sha256(data).hexdigest()
            if break_first and n == 0: digest = ("0" if digest[0] != "0" else "1") + digest[1:]
            lines.append(f"file {g} {len(data)} {digest}")
        return ("\n".join(lines) + "\n").encode()
    def signed(text, k): return text + b"sig " + k.sign(text).hex().encode() + b"\n"
    for g, data in items:
        p = os.path.join(out, "files", g.lstrip("/")); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, "wb").write(data)
    if kernel is not None: os.makedirs(os.path.join(out, "files"), exist_ok=True); open(os.path.join(out, "files", "KERNEL.BIN"), "wb").write(kernel)
    if loader is not None: os.makedirs(os.path.join(out, "files"), exist_ok=True); open(os.path.join(out, "files", "LOADER.EFI"), "wb").write(loader)
    open(os.path.join(out, "manifest.txt"), "wb").write(signed(body(False), key))
    if negative:
        open(os.path.join(out, "manifest-bad.txt"), "wb").write(signed(body(True), key))
        open(os.path.join(out, "manifest-forged.txt"), "wb").write(signed(body(False), other))
        open(os.path.join(out, "manifest-unsigned.txt"), "wb").write(body(False))
    return 0
sys.exit(main(sys.argv))
