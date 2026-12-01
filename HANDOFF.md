# Handoff — continue Caldera OS in a new session

*Written 2026-11-30. Read this first, then `docs/ROADMAP.md`, `docs/IDENTITY.md`, `CHANGELOG.md`.*

## Where things are
- This repository's root is the project root. The early design work was done with Codex; the design target is `docs/design/caldera-moodboard.png`.
- **The user's standing goal:** a complete, modern, *unique, not-Linux-based* Caldera OS with its own branding and ecosystem, a GUI desktop, and everything a stock Ubuntu/Windows/macOS install has. It is years of work: never claim it is done; keep an honest roadmap; build in dependency order; the Stop hook will keep saying the goal is unmet. The user also asked for: an SSH equivalent (Tether), git + GitHub (issues, version control, Pages marketing, wiki), and a GitHub-pulled auto/manual update system.

## Design target
**`docs/design/caldera-moodboard.png` is what Caldera must look like** (the user confirmed it is the Caldera board; the other directions Codex generated are other names). `CALDERA_DESIGN_SYSTEM.md` maps each element of it to its implementation status. The boot-time desktop (`kernel/gfx/`) is a static preview after it; the real work is the window system, compositor, input, fonts, icons, boot/installer/recovery screens, cursors.

## Standing directive from the owner
Keep improving the GUI's visual appeal **incrementally, every stretch of development**, until it looks as good as or better than the moodboard. The method and the current gap list are at the end of `CALDERA_DESIGN_SYSTEM.md`; progress screenshots go in `docs/design/progress/`. Next visual steps: wallpaper depth and haze, real fonts, window surfaces with soft shadows, richer icons, boot/installer/recovery screens.

## What exists (all verified in QEMU ARM64 `virt` only — never on VirtualBox or real hardware)
UEFI loader + kernel; exception frames, PMM, page tables/W^X, heap, preemptive scheduler (12 tasks), locks; EL0 processes, 33 syscalls (`kernel/abi.h`), capabilities (`CAP_DEBUG|SPAWN|NET`), IPC; virtio-blk/net, GICv2, PL011 console input with a tty line discipline; GPT + FAT32 + VFS (pipes, cwd); ELF loader, spawn/wait/kill; IPv4 stack (ARP/ICMP/UDP/DHCP/DNS/TCP, 16 TCP slots) behind a socket API (UDP, TCP client + `listen/accept`); shell with pipes, redirection, `if/while/for`, `$(…)`, globbing, `test`, `let`; 32 utilities (`ls cat grep sed diff find sort … fetch httpd nc host update`); SHA-256/HMAC; update manifest parser; **Caldera Update** (`update check|apply|status|rollback|auto`).

## How to build and test (each command was run and passed at the end of this session)
```
zsh tools/build-arm64.sh                 # kernel, loader, user programs, disk image (slow: this volume is slow)
zsh tools/run-qemu-arm64.sh              # boot; expect 17 "test passed" lines and no FAILED
zsh tools/test-arm64-memory.sh           # host suite (23+ passes, sanitizers inside)
CALDERA_NET_BOOT_SECONDS=120 zsh tools/test-net.sh   # host echo/HTTP servers + user-level sockets and fetch
zsh tools/test-httpd.sh                  # host curl against the guest web server
zsh tools/test-update.sh                 # guest updates itself from a host-served release
zsh tools/test-gui.sh                    # a user-space program opens a desktop window (needs Pillow)
zsh tools/test-input.sh                  # live desktop: injected keyboard/tablet/mouse events + screendumps (needs Pillow)
zsh tools/build.sh                       # the older x86 prototype still builds
```
Run QEMU tests **one at a time** (they share ports and `pkill qemu`). Boots need ~100 s on this machine; poll for "locking stress test passed" in the log rather than sleeping blindly.

## Working method that has served well
Implement → host tests (+ASan/UBSan) → QEMU boot test → **mutation check** (break the code on purpose, confirm a test fails, restore byte-identical) → docs/CHANGELOG/ROADMAP → regression. Tests print exact expected output; failures print what was seen. Be honest in summaries about what was not verified.

## Lessons and gotchas
- zsh: `print --`, unmatched globs, no GNU `timeout`; Bash tool calls time out at 120 s by default (use the timeout parameter or background + `until` loops).
- Syscalls run with IRQs masked (the net stack and tty rely on that); the net pump task masks explicitly. IRQs are only unmasked inside scheduler tasks.
- A real race was fixed late: `caldera_enter_user` must mask IRQs before loading ELR_EL1 (symptom: random init failures and an instruction abort at a kernel address). Verified statistically, no deterministic regression test.
- Time comes from the hardware counter (`ops_now`), not scheduler ticks (ticks are lost under host load).
- Update manifests are signed (Ed25519) when `/ETC/UPDATE.KEY` is installed, so plain HTTP is acceptable for updates; there is still no TLS for anything else.

## Update (second session, 2026-11-30)
Done and verified in QEMU + host tests: **kernel random source** (virtio-rng, `getrandom`, never a weak fallback; `docs/RANDOM.md`) and the **Tether handshake and record layer** with `tether`/`tetherd` exec channel, cross-checked against an independent Python implementation (`docs/TETHER.md`, `tools/test-tether.sh`, `tools/test-rng.sh`, `tools/tether_peer.py`). **Also done: `poll`, pty + Ctrl-C + interactive `tether -s` (issue 4), update key rotation/revocation (issue 6), TLS 1.3 + HTTPS fetch (issue 5), A/B kernel slots with in-guest staging over PCI (issue 8; the boot loader itself is not updatable), a wall clock + NTP, time zones, leap seconds, slewing and authenticated NTP (`zsh tools/test-time.sh`), a window-manager core, and a live desktop (virtio keyboard/tablet/mouse drivers + compositor, verified with injected input: `zsh tools/test-input.sh`).** **Not done from the owner's order: pty, signals, TLS 1.3 + HTTPS fetch, key rotation/revocation, GitHub Releases updates, A/B kernel updates** (issues 3-8 are still open). Practical notes: this machine's `~/Documents` is iCloud-synced and the disk was nearly full, which makes everything in it very slow; work in a clone outside iCloud (this session used a `git clone` in a scratch directory and pushed from there). Host QEMU boots print 17 `test passed` lines with the RNG device attached; `CALDERA_NO_RNG=1` omits it. `tools/boot-check.sh LOG` is a one-boot summary helper. Nested heredocs in shell commands break (a `PY` line inside a Python string ends the outer heredoc): use the file tools for such edits.

## Next steps, in order (the owner's stated order: RNG + HKDF → Tether handshake → `poll` → terminal device → TLS 1.3 → key rotation → pulling updates from GitHub → kernel/boot-loader updates; publishing the repo publicly was also requested)
1. **Publish: done** — https://github.com/noktirnal42/caldera-os (public), site at https://noktirnal42.github.io/caldera-os/, issues seeded from this list. The wiki is live and seeded. Git history was squashed to one clean commit for publication (the earlier local history is on the unpushed branch `local-history`). Remaining housekeeping: review `.github/workflows/ci.yml` on a real runner, keep labels and milestones in step with `MILESTONES.md`.
2. **Crypto still missing:** a random source (virtio-rng + jitter fallback), then the Tether handshake; later TLS needs more (ECDSA/RSA verification, P-256, X.509). Done and verified: SHA-256/512, HMAC, HKDF, ChaCha20-Poly1305, X25519, Ed25519 (RFC vectors + Python `cryptography` oracle).
3. **Updates:** signing is done (`/ETC/UPDATE.KEY`, `tools/make-update.py`). Rotation/revocation, A/B kernel updates and a real signed GitHub release (v0.1.1, issue 7 closed; `tools/make-release.sh`, `docs/RELEASES.md`) are done; the private seed lives in `~/.caldera-release/` OUTSIDE the repo.
4. **TLS 1.3 + certificate validation + trust store**, then HTTPS in `fetch` so `update` can pull GitHub Releases directly (`docs/UPDATES.md`).
5. **Tether** (`docs/TETHER.md`): needs `poll`, a pty/terminal device, signals (Ctrl-C → kill the foreground job), then `tetherd`/`tether`.
6. **Kernel gaps listed in `docs/ROADMAP.md`:** `poll`, signals, shared memory, bigger address space, environment variables, native filesystem, USB, PCIe, GICv3/device tree, SMP.
7. **GUI desktop:** virtio-gpu framebuffer + virtio-input, compositor, fonts, toolkit, then apps; follow `CALDERA_DESIGN_SYSTEM.md`.
8. Hardware targets: VirtualBox/PCI transports, then real ARM64 hardware.

## Open questions for the owner
- Update server: GitHub Releases + Pages (needs TLS first) or a relay you run in the meantime?
- Names: `tether`, `update`, `.cpk` packages are working names.
