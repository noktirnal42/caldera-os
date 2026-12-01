# Handoff — continue Caldera OS in a new session

*Written 2026-11-30. Read this first, then `docs/ROADMAP.md`, `docs/IDENTITY.md`, `CHANGELOG.md`.*

## CURRENT STATUS (third session, 2026-12-01) — read this first; older sections below are history

**Repo:** https://github.com/noktirnal42/caldera-os (public, `main`). Commit with `git -c user.name=noktirnal42 -c user.email=206658096+noktirnal42@users.noreply.github.com`, end messages with the Co-Authored-By line, never commit private keys (the release signing seed lives in `~/.caldera-release/`, outside the repo). Work in a scratch clone outside iCloud (`~/Documents` is iCloud-synced and slow); another Claude session ("opencode") also pushes to `main`: `git fetch` and rebase before pushing.

**Built and verified since the first handoff (all QEMU ARM64 `virt` + host tests; never real hardware):**
- Release v0.1.1 published (signed, flat layout) and pulled end-to-end from real GitHub; A/B kernel slots, in-guest kernel staging, boot-loader self-update (other session), ESP discovery from ACPI MCFG / device tree.
- Wall clock: PL031 RTC, SNTP + **symmetric-key NTP authentication** (SHA-256/384/512), **slewing** (500 ppm, step above 128 ms), **TAI + leap seconds** (27 built-in, announcements trusted only from authenticated servers), **time zones** (TZif + POSIX TZ footer in the kernel, `tz`, `date`, 66 zones in `/ETC/ZONEINFO`, desktop shows local time). NTS is NOT built.
- Desktop: virtio-input **and USB HID over xHCI** (keyboard, tablet, mouse), `input_core` (US layout, key repeat), compositor + window manager in the kernel, **user-space windows** (`WINDOW` syscall, window server, mapped shared-memory pictures, event wait, resize events), a **widget toolkit** (`user/gui.c`), `gdemo` demo app. Tests inject real input through QMP (`tools/qemu_input.py`).
- Network: IPv4 stack, TLS 1.3, **IPv6** (SLAAC, NDP, ICMPv6, UDP, **TCP**), user-space `ping6`, `host -6`, `nc` with v6, UDP6/TCP over IPv6 sockets (`CONNECT6`, `SENDTO6`, ...).

**Verification map (run one QEMU test at a time; each is a script in `tools/`):** `test-arm64-memory.sh` (host suite, sanitizers, Python/OpenSSL/dtc/zoneinfo oracles, ~5 min), then `test-clock|rng|kernel-update|loader-update|ab|tether|httpd|update|https|update-https|net|input|usb|gui|time|ipv6.sh`; `test-github-release.sh` needs internet. `tools/boot-check.sh LOG` = one boot summary (expect 17 `test passed`, 0 FAILED; 13-16 is normal when a harness stops at init). Mutation checking: `python3 -I tools/mutate.py tools/mutations/NAME.json` (specs from each module; survivors are documented equivalent mutants or were fixed by adding assertions). Method that works: implement -> host test (ASan/UBSan) with an **independent oracle** -> QEMU test -> mutation check -> docs/CHANGELOG/ROADMAP -> commit/push. Be honest about limits; never claim the whole goal is met.

**Known gotchas:** QEMU tests share ports and `pkill qemu`; the kernel image plus bss is limited to 1 MiB by the loader's fixed reservation (it is 1,019,036 bytes now: kernel task stacks, 16 KiB each, and the 106 KB VFS pool dominate; check `llvm-size -A build/arm64/kernel.elf` after raising any table, the link fails with a clear message); user stacks are 8 KiB (big buffers must be static); syscalls run with IRQs masked; `sed -i ''` on macOS; nested heredocs in shell break (write files with the editor tools or Python); CPython's zoneinfo mis-handles the plain day-of-year rule (documented in `tests/tz_test.c`); `test-input.py` asserts exact pixels of the QEMU 800x600 layout.

**Still open (honest list):** `update`/Tether over IPv6 URLs and https to IPv6 literals (AAAA and `fetch http://[..]` are done), DHCPv6/RDNSS; USB hot-plug behind hubs, SuperSpeed hubs, UAS, user-space access to USB storage (no mount syscall), real-hardware DMA coherency; general `mmap`/shared memory between programs, threads, signals beyond Ctrl-C, fork, dynamic linking, environment variables; compositor and net stack still live in the kernel; NTS; SMP, GICv3, power management, audio, GPU; fonts/text shaping, a real file manager/terminal/editor/settings; Swift/SDK story. The app/component gap analysis (what macOS ships, kernel vs userland, CLI/TUI/GUI, bundled vs installable, what waits on SDKs) is in `docs/APP_GAP_ANALYSIS.md` (169 inventory items, ten highest-leverage steps, phased roadmap P0-P16; its section 0 listed seven docs that disagreed with the code, which were corrected afterwards). Issues: #9 (visual gap), #10 (window system: clients and toolkit exist, much missing), #11 (VirtualBox/real hardware), #12 (Tether: rekeying, file copy) are open; #1-#8 are closed.

## Roadmap progress after the gap analysis (2026-12-01; order follows `docs/APP_GAP_ANALYSIS.md` section 4)

- **P0 done** (docs corrected, `tools/check-docs.py` in the host suite, `CALDERA_ABI_VERSION` 2). **P1 partly done:** `rename`, timestamps, `sysinfo`/`procinfo`, raised limits, window roles (bar, dock, popup, dialog) and scroll/focus/close events are in. **Still open in P1:** UTF-8 text-input events, pty window size and raw mode, screen capture capability, raw-disk capability, launching apps from the dock.
- **P2 started:** Terminal, Files, Edit and Settings exist (`user/term.c`, `files.c`, `edit.c`, `settings.c`, each with a pure model and a `tools/test-*.sh` QEMU test; Files, Edit and Settings are verified against the real disk image with mtools). Each starts from a marker file in `/ETC` (`TERM.ON`, `FILES.ON`, `EDIT.ON`, `SETTINGS.ON`, `SHELL.ON`, `GUI.ON`) read by `kernel/arch/aarch64/compositor_task.c`: there is no launcher, dock integration, app model or window-switcher beyond Alt-Tab yet, and no clipboard (needs IPC v2). Calculator (`calc.c`) and activity monitor (`mon.c`) exist too. Screenshot (`shot.c`, `CALDERA_CAP_SCREEN`) and image viewer (`view.c`, with the new `inflate.c`/`pngr.c`/`pngw.c` libraries) exist too. **Hardware prep (#11):** all virtio devices are found through `virtio_bus.c` on MMIO or PCI; `tools/test-pci.sh` runs a machine with no MMIO virtio at all; GIC/UART/timer addresses are still the QEMU `virt` constants (ACPI/DT discovery of those is the next step; kernel image headroom is only ~24 KB). **Known infrastructure fault:** QEMU's EDK2 firmware occasionally wedges before the loader; `tools/run-qemu-arm64.sh` has a watchdog that restarts it (see CHANGELOG P2e). Shared pieces: `user/guilist.h` (scrolling list geometry). The network service is not running in the desktop session, so desktop apps cannot use the network yet.
- **Run everything:** `zsh tools/build-arm64.sh && zsh tools/test-qemu-all.sh` (30 QEMU suites, one at a time; `test-github-release.sh` is only run by name, it needs the internet), `zsh tools/test-arm64-memory.sh` (host suite incl. mtools-checked FAT and `check-docs.py`).
- **Image budget:** kernel image plus bss must stay under 1 MiB (see gotchas); about 1,023,300 bytes now (about 24 KB of headroom).
- **Package manager (`user/pkg.c`, `kernel/pkg.c`, `tools/capp.py`, `tools/test-pkg.sh`):** signed `.cap` packages, `pkg install/list/info/verify/remove`, trust set `/ETC/PKG.KEY`, records `/ETC/PKG/NAME.REC`, installs into `/APPS/NAME`; host-tested against an independent Python reference, guest-mutation script `tools/mutate-pkg-guest.py` (8 mutants, all caught; one equivalent mutant documented in the script). **`ipv6` suite:** `host -6` needs the host's first resolver to be usable by QEMU's user-mode DNS forwarder; on a phone hotspot it is a scoped link-local IPv6 address and that single check fails (environmental, not a regression).
- **Release:** v0.1.1 is published (owner-approved earlier). A v0.1.0-alpha pre-release was requested by a peer session only; it was not published because no owner message authorised it.

## Where things are
- This repository's root is the project root. The early design work was done with Codex; the design target is `docs/design/caldera-moodboard.png`.
- **The user's standing goal:** a complete, modern, *unique, not-Linux-based* Caldera OS with its own branding and ecosystem, a GUI desktop, and everything a stock Ubuntu/Windows/macOS install has. It is years of work: never claim it is done; keep an honest roadmap; build in dependency order; the Stop hook will keep saying the goal is unmet. The user also asked for: an SSH equivalent (Tether), git + GitHub (issues, version control, Pages marketing, wiki), and a GitHub-pulled auto/manual update system.

## Design target
**`docs/design/caldera-moodboard.png` is what Caldera must look like** (the user confirmed it is the Caldera board; the other directions Codex generated are other names). `CALDERA_DESIGN_SYSTEM.md` maps each element of it to its implementation status. The boot-time desktop (`kernel/gfx/`) is a static preview after it; the real work is the window system, compositor, input, fonts, icons, boot/installer/recovery screens, cursors.

## Standing directive from the owner
Keep improving the GUI's visual appeal **incrementally, every stretch of development**, until it looks as good as or better than the moodboard. The method and the current gap list are at the end of `CALDERA_DESIGN_SYSTEM.md`; progress screenshots go in `docs/design/progress/`. Next visual steps: wallpaper depth and haze, real fonts, window surfaces with soft shadows, richer icons, boot/installer/recovery screens.

## What exists (all verified in QEMU ARM64 `virt` only — never on VirtualBox or real hardware)
UEFI loader + kernel; exception frames, PMM, page tables/W^X, heap, preemptive scheduler (12 tasks), locks; EL0 processes, 47 syscalls (`kernel/abi.h`), capabilities (`CAP_DEBUG|SPAWN|NET`), IPC; virtio-blk/net, GICv2, PL011 console input with a tty line discipline; GPT + FAT32 + VFS (pipes, cwd); ELF loader, spawn/wait/kill; IPv4 stack (ARP/ICMP/UDP/DHCP/DNS/TCP, 16 TCP slots) behind a socket API (UDP, TCP client + `listen/accept`); shell with pipes, redirection, `if/while/for`, `$(…)`, globbing, `test`, `let`; 32 utilities (`ls cat grep sed diff find sort … fetch httpd nc host update`); SHA-256/HMAC; update manifest parser; **Caldera Update** (`update check|apply|status|rollback|auto`).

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
