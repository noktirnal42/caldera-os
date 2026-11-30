# Caldera OS

**A desktop with depth.**

Caldera is a from-scratch operating system: its own kernel, executable and update formats, network stack and (in progress) desktop. It is **not Linux-based**, not a distribution, and not a hosted or browser-based shell (see [docs/IDENTITY.md](docs/IDENTITY.md)). The primary target is ARM64 UEFI; everything so far has run **only under QEMU**.

![The Caldera desktop preview, rendered by the kernel and captured from QEMU](docs/design/progress/2026-11-30-desktop-v2.png)

*The boot-time desktop preview, drawn by the kernel (a static composition, not yet a window system). The target it is being grown toward is the [design moodboard](docs/design/caldera-moodboard.png).*

## Status (honest)
Working and tested in QEMU: UEFI boot, preemptive kernel with user mode and capabilities, FAT32 and a VFS with pipes, a shell with control flow, about 30 command-line tools, an IPv4 stack with TCP/UDP sockets, an HTTP client and web server, signed over-the-air updates (Ed25519, staged apply, rollback), crypto primitives (SHA-256/512, ChaCha20-Poly1305, X25519, Ed25519), and a 2D drawing library with a first desktop preview.

Not yet: a window system and real desktop, TLS, USB, GPU, a real filesystem, installer, package manager, browser, remote login (designed: [Tether](docs/TETHER.md)), and any run on real hardware or VirtualBox. The full inventory is [docs/ROADMAP.md](docs/ROADMAP.md); the history is [CHANGELOG.md](CHANGELOG.md).

## Try it
Requires an Apple Silicon Mac with LLVM, QEMU and mtools (`brew install llvm qemu mtools`).
```
zsh tools/build-arm64.sh            # kernel, loader, user programs, disk image
zsh tools/run-qemu-arm64.sh         # boot; the console shows the test results
zsh tools/test-arm64-memory.sh      # host test suite (sanitizers, RFC vectors, fuzzing)
zsh tools/screenshot-arm64.sh       # boot headless and capture the desktop to build/arm64/desktop.png
```
A healthy boot prints 17 `test passed` lines and no `FAILED`.

## Documentation
- [Design system](CALDERA_DESIGN_SYSTEM.md) and the [moodboard](docs/design/caldera-moodboard.png) (the visual target)
- [Roadmap](docs/ROADMAP.md), [milestones](MILESTONES.md), [architecture](docs/ARCHITECTURE.md), [ARM64 boot and kernel notes](docs/ARM64_BOOT.md)
- [Updates](docs/UPDATES.md), [Tether (remote login)](docs/TETHER.md), [GitHub workflow](docs/GITHUB.md)
- [Contributing](CONTRIBUTING.md), [Code of Conduct](CODE_OF_CONDUCT.md), [Security policy](SECURITY.md)
- [HANDOFF.md](HANDOFF.md): where work stands and what comes next

## Licence
Apache License 2.0 (see [LICENSE](LICENSE) and [NOTICE](NOTICE)). Caldera does not use Linux or GPL code in its kernel or base system.
