# What makes Caldera its own system

Caldera is **not Linux-based** and will not become a Linux distribution. This file is the rule that keeps it that way, and the list of things that must be Caldera's own.

## Hard rules
1. **No Linux kernel, no Linux userland ABI.** Caldera's system-call numbers, error codes, executable layout and filesystem semantics are its own (`kernel/abi.h` is the source of truth). Nothing may be added "because Linux does it" without a written reason in `docs/DECISIONS.md`.
2. **No GPL code in the kernel or base system.** Permissive-licence code may be vendored with its licence file; GPL/LGPL software can only ever be an optional, separately-distributed package.
3. **POSIX is a compatibility layer, not the foundation.** A libc and a POSIX-ish surface exist so mature software can be ported (see `docs/ROADMAP.md`, section 7). Where Caldera's model is better, Caldera wins and the layer documents the difference.
4. **The brand is part of the product.** Name, mark, colours, type and motion come from `CALDERA_DESIGN_SYSTEM.md`. Every user-visible surface (boot, installer, login, shell, updater, errors, docs site) uses it.

## What is Caldera's own (and its status)
| Piece | Caldera's version | Status |
|---|---|---|
| Kernel, scheduler, memory, IPC | written from scratch (`kernel/`) | working on QEMU ARM64 |
| Capability model | per-process rights (`CALDERA_CAP_*`), IPC handles | partial |
| Executable and package formats | flat/ELF programs today; signed package archive planned; the name is unsettled (`.capp` in `docs/SWIFT_SUPPORT.md`, `.cpk` earlier; `docs/APP_GAP_ANALYSIS.md` section 5.4 proposes a split) | partial / design |
| Remote login and file transfer | **Tether** (`docs/TETHER.md`) — not SSH-compatible | crypto primitives started; protocol designed |
| Updates | **Caldera Update** (`docs/UPDATES.md`) — signed manifests, staged apply, rollback | client in progress |
| Desktop | compositor and shell with the Strata/Vault/Field/Climate language | partial: software compositor, window manager core, user-space windows and a small toolkit exist; no shell, dock or apps in the Strata language |
| Application SDK | Swift-based (`docs/SWIFT_SUPPORT.md`) | planned |
| Developer experience | GitHub-hosted issues, wiki, Pages site (`docs/GITHUB.md`) | prepared, not yet published |

## Naming
Tools keep short, plain command names (`ls`, `cat`, `fetch`, `update`, `tether`). Services, protocols and formats get Caldera names. Avoid reusing other projects' names for anything that is not compatible with them.
