# Caldera releases

**Pre-alpha. Caldera OS runs only in QEMU (ARM64 UEFI) today; a release is a research snapshot, not a product.** See `README.md` and `docs/ROADMAP.md` for what exists and what does not.

## What a release contains
GitHub Release assets in a flat layout (`tools/make-release.sh`):
- `manifest.txt` — the signed Caldera Update manifest (`docs/UPDATES.md`): version, a monotonically increasing serial, the SHA-256 of every file and of the kernel, and an Ed25519 signature over all of it.
- `BIN-NAME.ELF` — one asset per user program (guest path `/BIN/NAME.ELF`).
- `KERNEL.BIN` — the kernel image to stage into the inactive A/B boot slot.

## The release signing key
Releases are signed with this Ed25519 public key (64 hex digits). Install it as `/ETC/UPDATE.KEY` on the system that should accept them:

```
42293ddae8e40054d1e8eb530c61ebec7be80d88e6edfb843f6a1b77d7f1c8c2
```

The private seed lives outside this repository (`~/.caldera-release/release.seed` on the maintainer's machine) and is never committed. If it is ever lost or leaked, rotate keys as described in `docs/UPDATES.md` ("Key rotation and revocation").

## Pulling a release
In `/ETC/UPDATE.CFG`:

```
server=https://github.com/noktirnal42/caldera-os/releases/latest/download
layout=flat
```

then `update check` / `update apply`. The client follows GitHub's redirects over TLS 1.3, verifies the manifest signature against `/ETC/UPDATE.KEY`, checks every file's size and SHA-256, installs with a rollback journal, and stages the kernel into the inactive boot slot on trial. A trust store (`/ETC/TRUST.BIN`, `tools/make-trust.py`) is required for HTTPS.

## Verifying by hand
```
curl -sLO https://github.com/noktirnal42/caldera-os/releases/latest/download/manifest.txt
python3 - <<'PY'
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
t = open("manifest.txt","rb").read(); i = t.rindex(b"sig "); body, sig = t[:i], bytes.fromhex(t[i+4:].split()[0].decode())
Ed25519PublicKey.from_public_bytes(bytes.fromhex("42293ddae8e40054d1e8eb530c61ebec7be80d88e6edfb843f6a1b77d7f1c8c2")).verify(sig, body); print("signature ok")
PY
```
