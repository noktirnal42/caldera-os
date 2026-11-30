# Caldera Milestones

ARM64 is the primary target as of 2026-11-29. Existing M1/M2 checks below refer to x86_64 unless explicitly identified as ARM64.

## ARM64 bring-up

- [x] Build AArch64 UEFI loader and freestanding kernel.
- [x] Observe UEFI loader, ExitBootServices, kernel entry, memory-map and framebuffer handoff in QEMU TCG.
- [x] Install early EL1 exception vectors and verify a deliberate breakpoint report in QEMU.
- [x] Allocate and test two conventional-memory pages using a QEMU-specific early bump arena.
- [x] Draw and visually verify a temporary ARM64 GOP framebuffer diagnostic in QEMU.
- [x] Read ARM generic counter frequency and observe counter advancement in QEMU.
- [x] Receive ten ARM physical-timer interrupts in an opt-in QEMU GICv2 diagnostic.
- [x] Switch cooperatively between two ARM64 kernel contexts on separate stacks in QEMU.
- [x] Verify a bounded two-worker round-robin and finished-state test in QEMU.
- [x] Expose a four-slot cooperative kernel task interface and test creation, yield, dispatch budget, and capacity in QEMU.
- [x] Exchange messages between cooperative kernel tasks using a bounded channel in QEMU.
- [x] Package and boot an ARM64 FAT32 raw disk image in QEMU.
- [x] Package and boot an ARM64 GPT disk image with a FAT32 ESP in QEMU (CRC-validated).
- [ ] Add installer/recovery partitions to the GPT image and validate it in VirtualBox.
- [x] Protected user processes at EL0 with private address spaces, system calls, capability-gated channel IPC, contained faults and preemption of user code, proven in QEMU with hostile programs and mutation checks.
- [x] ELF loader, process table, spawn/wait syscalls; programs run from the FAT disk (init launches and reaps other programs), verified in QEMU with a mutation check.
- [x] VFS with file descriptors, 12 file/directory/pipe syscalls, FAT positional writes, argv, stdio inheritance, a small libc and seven utilities (echo, cat, ls, wc, mkdir, rm, cp); real pipelines verified in QEMU.
- [ ] A shell with pipelines and scripts, keyboard/terminal input, working directory and environment, fork or its equivalent, signals, user threads, shared memory, handle transfer, sockets as a user-space service, a fuller libc (musl), more coreutils.
- [x] HTTP/1.1 client (Content-Length, chunked, read-until-close) verified against a real server.
- [ ] Network next steps: TLS, IPP/eSCL printing and scanning client, TCP congestion control and SACK, IPv6, interrupt-driven virtio-net, USB, audio, graphics, Wi-Fi.
- [x] virtio transport, virtqueues and a polled virtio-blk driver, host-tested against a device model and QEMU-verified on real read-write and read-only disks.
- [x] General interrupt layer, interrupt-driven virtio-blk, timed blocking; GPT and a read/write FAT32 driver verified against mtools; virtio-net and an IPv4 stack (ARP, ICMP, UDP, DHCP, DNS, TCP) verified against the host's own TCP/UDP through QEMU.
- [ ] Driver foundations: device tree, GICv2/v3 interrupt delivery to user space, PCIe, MMIO/DMA capabilities, then virtio devices, TCP/IP, IPP/eSCL print and scan, USB, audio, graphics, Wi-Fi (see docs/ARCHITECTURE.md).
- [x] Save a full exception frame on all 16 EL1 vectors, with a recoverable-fault policy and QEMU tests.
- [x] Bitmap physical page allocator with free, contiguous allocation and accounting (host-tested, QEMU-verified).
- [x] Kernel-owned page tables (identity map, W^X, boot-stack guard page, device and non-cacheable framebuffer attributes) switched in via TTBR0; protections proven by faults in QEMU.
- [x] Kernel heap (boundary-tag, coalescing, aligned allocation, poison and verify) host-tested including a sanitizer run and QEMU-verified.
- [x] Preemptive round-robin scheduler (timer-driven switches from IRQ context, sleep and idle, watchdog) with a register-torture proof in QEMU and mutation checks.
- [x] IRQ-masking locks with fail-stop misuse detection; preempt-safe page allocator, heap and channels, proven by a QEMU preemption stress test that fails when locks are compiled out.
- [x] Working directories, a shell with pipes/redirection/scripts, ten utilities, and interrupt-driven console input (PL011 RX + tty line discipline); verified in QEMU with a UART loopback test and typed interactive sessions (not yet with a real host keyboard).
- [ ] Sleeping mutex, blocking channel receive, priorities; SMP spinlocks; interrupt-latency measurement.
- [ ] Runtime map/unmap API, task-stack guards, higher-half kernel and user address spaces, multi-region memory, heap locking/realloc, general interrupt controller (device discovery, multiple sources).
- [ ] Implement production framebuffer rendering and native services.
- [ ] Validate ARM64 on VirtualBox and QEMU hardware acceleration.

## M0 — Identity and constraints

**Status: complete**

- [x] Select Caldera name and visual direction.
- [x] Record no-Linux platform boundary.
- [x] Establish initial color, typography, surface, motion, and accessibility rules.
- [ ] Create source-of-truth production logo and asset manifest.
- [ ] Resolve the legal/domain clearance process before public naming.

## M1 — Toolchain and boot proof

**Status: verified in QEMU**

- [x] Choose LLVM/Clang + linker path that produces a UEFI-compatible loader on macOS.
- [x] Add minimal UEFI definitions in `bootloader/uefi.h`.
- [x] Implement loader entry and framebuffer/serial diagnostics.
- [x] Implement kernel handoff and halt loop.
- [x] Verify in x86_64 QEMU with a recorded command and artifact hash.

Evidence: [M1 boot proof](docs/BOOT_PROOF.md).

## M2 — Kernel foundations

**Status: partial; early CPU tables and physical-page arena verified in QEMU**

- [x] GDT/IDT tables loaded with a default exception gate.
- [x] Early physical-page arena discovers a conventional-memory region and passes a write test.
- [x] Legacy PIC/PIT IRQ0 timer reaches the kernel and produces ten verified ticks.
- [ ] Exception-frame diagnostics and deliberate fault tests.
- [ ] Full physical and virtual memory management.
- [ ] APIC timer and scheduler.
- [ ] Process/address-space contract.
- [ ] ACPI and device abstraction boundary.

## M3 — Native session and graphics

**Status: not started**

- [ ] Framebuffer abstraction and software compositor.
- [ ] Input event model.
- [ ] Window/surface protocol.
- [ ] Native Strata shell first frame.
- [ ] Caldera boot mark rendered from a real asset.

## M4 — Storage, applications, SDK

**Status: not started**

- [ ] Native storage abstraction and filesystem.
- [ ] Vault, Field, and Climate first-party applications.
- [ ] Application packaging and permissions model.
- [ ] SDK headers, libraries, templates, and debugger/diagnostic tools.

### M4A — Agent application bundle

**Status: planned; not implemented**

- [ ] Define the Caldera agent app packaging, permissions, and secrets migration model.
- [ ] Bundle a Codex desktop client/port using an official distributable or permitted source.
- [ ] Bundle a Claude desktop client/port using an official distributable or permitted source.
- [ ] Bundle an OpenCode desktop client/port using its available source and license terms.
- [ ] Provide native Caldera integrations for terminal, files, windows, notifications, and agent-control capabilities.
- [ ] Migrate user-approved settings, profiles, MCP endpoints, and non-secret preferences from macOS.
- [ ] Require fresh authentication or explicit secret import; never copy credentials silently.
- [ ] Verify all three apps as native packaged applications inside Caldera VMs.

## M5 — Installer, recovery, and VM validation

**Status: not started**

- [ ] Native installer and recovery environment.
- [ ] Reproducible x86_64 disk image packaging.
- [ ] QEMU boot and interaction verification.
- [ ] VirtualBox boot and interaction verification.
- [ ] Apple Silicon emulation instructions.

### M4B — Swift application platform

**Status: planned; blocked on process/ABI/SDK foundations**

- [ ] Stabilize Caldera processes, address spaces, syscalls, IPC, and capabilities.
- [ ] Define and test the versioned C application ABI.
- [ ] Produce a pinned Swift toolchain/SDK spike for `x86_64-unknown-none`.
- [ ] Compile and boot a minimal Swift user program in QEMU.
- [ ] Implement the initial Caldera Swift runtime and standard-library subset.
- [ ] Implement `CalderaUI` and ship a Swift Climate prototype.
- [ ] Add Swift debugging, crash diagnostics, packaging, and compatibility policy.

## Reporting rule

Each milestone update must include exact files changed, commands run, tests and observed results, limitations, and the next milestone. Never label a build or simulator assumption as VM or hardware verification.
