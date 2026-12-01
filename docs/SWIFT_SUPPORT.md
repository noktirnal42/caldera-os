# Swift Support Plan

**Status: planned; no Swift target or runtime implemented.**

Swift is a viable long-term Caldera application language, but it should remain outside the bootloader and kernel.

## Language boundary

- Bootloader: C (AArch64 UEFI; an x86_64 port is retained but secondary).
- Kernel bring-up: C and assembly currently; Rust remains a possible later service/kernel migration.
- Native services: Rust or C.
- Stable application ABI: versioned C-compatible ABI with fixed-width types, opaque handles, explicit ownership, and capabilities.
- Swift runtime and UI: user space only, using C ABI imports and Caldera-native frameworks.
- First-party apps: Swift where the runtime and SDK support it.

## Staged plan

1. **Toolchain spike** — pin a Swift toolchain and custom `aarch64-unknown-none` Caldera target (the primary architecture; x86_64 is secondary); compile a minimal program against a C-provided logging function.
2. **Caldera runtime** — add process entry, allocation, traps, thread-local storage, synchronization, and basic time/environment shims.
3. **Standard-library subset** — begin with `String`, `Array`, `Optional`, collections, numeric types, Unicode, errors, and selected algorithms; avoid promising full Foundation or Swift Concurrency initially.
4. **C SDK imports** — expose filesystem, windowing, input, graphics, clipboard, notifications, secure storage, capabilities, and diagnostics through `libcaldera`.
5. **CalderaUI** — create a native Swift UI framework over the Caldera compositor protocol. This is Caldera's own framework, not SwiftUI, AppKit, or a browser wrapper.
6. **Packaging** — support signed `.capp` packages with architecture, ABI, capabilities, resources, accessibility metadata, and runtime requirements.
7. **First-class support** — provide reproducible toolchain installation, `caldera swift build`, templates, QEMU-tested apps, debugging, crash diagnostics, and a compatibility policy.

## Current limitation

The current Caldera codebase has a user process model, a 45-call syscall ABI (`kernel/abi.h`), capability IPC, a compositor with a user-space window protocol and a small C toolkit (`user/gui.c`), but no SDK, no floating point or heap at EL0, no threads or thread-local storage, and no app bundle format; see `docs/APP_GAP_ANALYSIS.md` section 5 for what Swift needs first. A compiler accepting a target triple would not by itself prove that Swift can link or run on Caldera. Embedded Swift is promising for the eventual freestanding toolchain, but its official documentation still describes it as experimental.

## Keep out of the kernel

The Swift runtime, standard library, GUI framework, JSON/HTTP/TLS, MCP/agent APIs, bundled agent clients, package manager, text shaping, and accessibility policy all belong in user space.
