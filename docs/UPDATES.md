# Caldera Update: pull updates from GitHub, verify them, apply them, roll back

**Status: working for user-space files over plain HTTP: signed manifests (Ed25519), SHA-256 verification, staged apply with journal and rollback, manual and automatic modes. Not yet: pulling from GitHub directly (needs TLS), kernel/boot-loader updates, key rotation.**

## What is updated
- **Packages** — the base system is a set of files under `/BIN`, `/ETC`, … described by a release manifest. User-space files can be replaced while the system runs.
- **Kernel and boot loader** — live on the EFI System Partition. Updating them needs write access to the ESP and a fallback entry (A/B slots), so this comes after package updates.

## Source of updates
GitHub Releases of the project repository (`releases/latest` plus a `manifest` asset), mirrored on the project's GitHub Pages site. **Reaching GitHub needs HTTPS, which needs TLS 1.3 + certificate validation — not built yet.** Until then:
- the client speaks plain HTTP to a configurable **update server** (a mirror, or a small relay run by the user: `tools/update-server.py`), and
- *the transport does not need to be trusted*, because every manifest is **signed** (Ed25519, planned) and every file is checked against its SHA-256 in the signed manifest. A hostile network can delay updates but not change them. The vendor's public key is installed as `/ETC/UPDATE.KEY`; when it exists the client **requires** a valid signature and refuses unsigned or wrongly signed manifests before downloading anything (without the key file it warns that manifests are unauthenticated). Keys are made with `tools/make-update.py genkey`; the private seed stays outside the repository. There is no key rotation or revocation yet: replacing the key means replacing `/ETC/UPDATE.KEY` by other means.
- Rollback protection: manifests carry a monotonically increasing `serial`; the client refuses an older one.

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
