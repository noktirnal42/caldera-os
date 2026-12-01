# Caldera Update: pull updates from GitHub, verify them, apply them, roll back

**Status: working for user-space files and kernel slots over HTTP and HTTPS (TLS 1.3): signed manifests (Ed25519), key rotation and revocation, SHA-256 verification, staged apply with journal and rollback, manual and automatic modes, in-guest kernel staging into A/B slots, and boot-loader self-update. A signed GitHub release (v0.1.1) is published.**

## What is updated
- **Packages** — the base system is a set of files under `/BIN`, `/ETC`, … described by a release manifest. User-space files can be replaced while the system runs.
- **Kernel (A/B slots on the ESP)** — implemented in the loader and host tooling **and driven from inside the running system** (`update apply` stages the kernel in the inactive slot on trial through `CALDERA_SYS_BOOTSLOT`; verified by `tools/test-kernel-update.sh`). `\EFI\CALDERA\KERNELA.BIN` and `KERNELB.BIN` are two complete kernels and `BOOT.CFG` (`kernel/bootcfg.h` documents the format) names the `active` one, an optional `trial` slot with `tries` boots left, and an optional SHA-256 per slot. The loader (`bootloader/main.c`) spends a try and writes `BOOT.CFG` **before** jumping, so a trial kernel that hangs or crashes uses itself up and the next boot falls back to the active slot; a slot whose file does not match its hash is never booted; a missing `BOOT.CFG` boots the legacy `KERNEL.BIN`. A healthy new system confirms itself (`bootcfg_confirm`), which makes the trial slot active. Verified in QEMU on a real FAT32 disk image by `tools/test-ab.sh` (trial boots, spent tries persisted, abandonment, confirmation, tamper refusal, and **rollback of a garbage kernel that hangs**) and by `tests/bootcfg_test.c` (200,000 random event sequences, fuzzed parser, seven mutations caught). **In-guest staging (done):** the kernel now reaches the ESP itself (PCI ECAM enumeration, a virtio-PCI transport for the existing virtio drivers, the FAT driver on the ESP; `kernel/arch/aarch64/pci.c`, `virtio_pci.c`, `esp.c`). A manifest may carry `kernel SIZE SHA256` (at most 512 KiB, served as `/files/KERNEL.BIN`); `update apply` downloads it, checks size and hash, and the `BOOTSLOT` syscall (needs the new `CALDERA_CAP_BOOT` right) writes it to the inactive slot and puts it on trial for 3 boots. The new kernel's `init` calls CONFIRM only when all its checks passed, which makes the slot active; if it never confirms, the loader rolls back after the trial boots. `tools/test-kernel-update.sh` runs the whole chain in QEMU (signed release over HTTP, stage, trial boot of the new kernel, self-confirmation, third boot as active) and `tools/bootslot.py` remains as a host-side equivalent.
**Boot-loader self-update (done):** a signed manifest may carry `loader <size> <sha256>` (served as `/files/LOADER.EFI`, `tools/make-update.py build ... --loader BOOTAA64.EFI`); `update apply` verifies it and `CALDERA_SYS_BOOTSLOT` op `CALDERA_BOOT_STAGE_LOADER` replaces `\EFI\BOOT\BOOTAA64.EFI` with read-back verification, a byte-identical backup at `\EFI\BOOT\BOOTAA64.BAK`, restore-on-failure, and flush; verified in QEMU by `tools/test-loader-update.sh`. **Not provided:** atomic rename (recovery from a power loss inside the few-write replace window is manual from `BOOTAA64.BAK`), Secure Boot, or firmware fallback to `BOOTAA64.BAK`; no A/B for the loader itself.
**Missing (honest):** the loader needs no signature check beyond the configured hash (no Secure Boot, the ESP is trusted storage; the manifest signature protects the download); the ESP is found by QEMU's fixed ECAM address and a modern virtio-blk-pci device (a real port needs ACPI/DT discovery and NVMe/AHCI/USB drivers); a failure while the kernel image is being copied can leave a half-written inactive slot, which is harmless because its hash will not match.

## Source of updates
GitHub Releases of the project repository (`releases/latest` plus a `manifest` asset), mirrored on the project's GitHub Pages site. **Reaching GitHub needs HTTPS: TLS 1.3 with certificate validation now exists (`kernel/tls.c`, `kernel/x509.c`; `/ETC/TRUST.BIN` holds the trusted roots, the kernel's wall clock (RTC at boot, `ntp -s`) gives the date, `/ETC/TIME` is only a manual fallback) and `update` works over `server=https://...` with `layout=flat` for GitHub release assets (verified against a local TLS server and a real github.com redirect). **v0.1.1 is published** (https://github.com/noktirnal42/caldera-os/releases/tag/v0.1.1, signed with the key in `docs/RELEASES.md`) and `tools/test-github-release.sh` pulls it in the guest from the real GitHub (redirects, TLS 1.3, signature check, program repair, kernel staged on trial). Plain HTTP stays possible:
- the client speaks plain HTTP to a configurable **update server** (a mirror, or a small relay run by the user: `tools/update-server.py`), and
- *the transport does not need to be trusted*, because every manifest is **signed** (Ed25519, planned) and every file is checked against its SHA-256 in the signed manifest. A hostile network can delay updates but not change them. The vendor's public key is installed as `/ETC/UPDATE.KEY`; when it exists the client **requires** a valid signature and refuses unsigned or wrongly signed manifests before downloading anything (without the key file it warns that manifests are unauthenticated). Keys are made with `tools/make-update.py genkey`; the private seed stays outside the repository. Key rotation and revocation: see below.
- Rollback protection: manifests carry a monotonically increasing `serial`; the client refuses an older one.

## Key rotation and revocation
`/ETC/UPDATE.KEY` is a *set* of keys, one per line: `<64 hex>` trusted, `revoked <64 hex>` retired (comments with `#`; the old one-key file is still valid). A manifest must be signed by any trusted key. A *verified* manifest may add `trust <64 hex>` and `revoke <64 hex>` lines (before `sig`, so they are signed; up to 4 of each), which the client applies **before installing any file** and saves to the key file:
- a revoked key stays revoked for ever and can never be trusted again, even by a manifest a trusted key signed;
- a change that would leave no trusted key is refused (no lock-out), and a refused change leaves the key file untouched;
- trusting and revoking the same key in one manifest is refused; `update check` only reports pending key changes, `update apply` makes them (a pure-rotation release with no files works).
Typical rotation: release N signed by the old key with `trust NEW`; release N+1 signed by NEW with `revoke OLD` (or both in one step: sign with OLD, `trust NEW`, `revoke OLD`). `tools/make-update.py build ... --trust HEX --revoke HEX` makes such manifests.
**Honest limit:** revocation protects a client only once it has seen the revoking manifest; a client that missed it still trusts a leaked key, so rotate *before* retiring a key and treat a leaked signing key as an incident (ship the revocation first, from the new key). There is no offline "root of roots" and no threshold signing yet.

## Manifest (text, one record per line, easy to parse in a freestanding client)
```
caldera-manifest 1
channel stable
serial 42
version 0.9.0
file /BIN/ECHO.ELF 4160 <sha256-hex>
file /BIN/INIT.ELF 34416 <sha256-hex>
…
sig <ed25519-hex>        # over every byte above this line
```

## Client behaviour (`update`)
- `update check` — fetch the manifest, compare `serial` with `/ETC/UPDATE.STATE`, print what would change.
- `update apply` — download changed files into `/UPDATE/STAGE/`, verify size and SHA-256 of each, then replace files one at a time keeping the old copy in `/UPDATE/OLD/`; write the new state last. A failure at any point restores `/UPDATE/OLD/`.
- `update status`, `update rollback`.
- **Automatic updates**: `/ETC/UPDATE.CFG` (`auto=off|check|apply`, `server=…`, `channel=…`). At boot `init` runs `update check --quiet` (or `apply` for `auto=apply`) in the background; the default is `check` so nothing changes without the user's say-so.
- Never update a file that is open for writing by another process; changes to `init` and the shell take effect on the next boot/login.

## Publishing (maintainers)
`tools/make-update.sh` builds the tree, writes the manifest and (later) signs it with the release key; a GitHub Actions workflow (`.github/workflows/release.yml`) runs it for tags and uploads the assets. The release signing key is **never** stored in the repository.
