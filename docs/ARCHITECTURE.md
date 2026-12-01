# Caldera Architecture Contract

**Status: proposed architecture; M1 bootloader/kernel proof implemented, later subsystems not started.**

The primary architecture is now AArch64 UEFI; x86_64 is retained as a secondary port. The ARM64 proof uses QEMU virt and PL011 serial, with a fixed kernel load address. Architecture-specific interrupt, timer, and paging implementations remain outstanding.

## Boot and execution model

1. UEFI firmware loads Caldera's owned AArch64 EFI loader (`bootloader/main.c`).
2. The loader discovers memory, framebuffer, ACPI, and boot-volume metadata through UEFI protocols.
3. The loader validates and places the Caldera kernel and initial service bundle.
4. The loader exits boot services and transfers control to the kernel entry point.
5. The kernel establishes page tables, interrupt handling, timers, a physical/virtual memory manager, and a scheduler.
6. Native services bring up storage, input, graphics, compositor, and the desktop shell.

## Layer boundaries

- `bootloader/` — UEFI entry, loader protocols, kernel image loading, framebuffer handoff.
- `kernel/` — freestanding kernel: `arch/aarch64` (primary), `arch/x86_64` (bring-up only), `gfx/` (compositor, window manager, window server), network, TLS, time and filesystem code.
- `user/` — EL0 programs: shell, utilities, `init`, the widget toolkit (`gui.c`) and demo apps. The planned `services/`, `shell/`, `apps/` and `sdk/` directories below do **not** exist yet; their parts are in `kernel/` or `user/` today (`docs/APP_GAP_ANALYSIS.md`).
- Planned, not present: `services/` (native process, storage, input, display and session services), `shell/` (Strata shell), `apps/` (Vault, Field, Climate, installer, recovery; `apps/agents/` for agent clients), `sdk/` (ABI, windowing, graphics, storage, input, build tooling).
- `assets/` — source artwork, exports, procedural wallpaper source, and metadata.
- `tools/` — reproducible macOS build and VM packaging scripts.
- Planned, not present: `agent/` — native agent-control service and MCP-compatible host bridge.

## Agent control plane

Caldera may provide first-class agent control, but the control plane is deliberately layered:

1. The UEFI loader exposes only a narrow recovery/debug entry path for signed boot directives.
2. The kernel exposes typed, versioned, capability-checked control and diagnostic primitives through native IPC/syscalls. It does not parse MCP or accept arbitrary remote memory writes.
3. A native Caldera agent service implements MCP or an MCP-compatible adapter in user space and translates approved tools into kernel and service requests.
4. Host transport can use virtio-serial, vsock, or an authenticated local channel depending on the VM target.

The default policy is read-only telemetry. Process control, filesystem mutation, device operations, kernel debugging, and recovery actions require separate capabilities, audit records, scoped sessions, rate limits, and explicit confirmation for destructive operations. Development images may expose a kernel debugger; production images must keep raw kernel-memory mutation disabled by default.

## Bundled agent applications

Caldera's application bundle is planned to include Codex desktop, Claude desktop, and OpenCode desktop as agent workspaces. The implementation route is license- and distribution-dependent: use official installers or source that permits redistribution/porting, and build a native Caldera client when an existing desktop binary cannot run on Caldera. The apps must integrate with Caldera's native windowing, files, terminal, notifications, secure storage, and agent-control service rather than relying on a browser shell.

## Independence rule

The runtime stack must not require a Linux kernel, Linux userspace, BusyBox, systemd, GNU/Linux compatibility, Electron, a browser engine as the shell, or a hosted operating system. LLVM/Clang may be used as a host compiler, but compiled runtime components must target Caldera's own ABI and contracts.

## Verification labels

Every milestone report must classify evidence as one of:

- **Implemented** — source exists and is reviewed.
- **Built but untested** — build completed, execution not observed.
- **Verified in QEMU** — behavior observed in QEMU with the command recorded.
- **Verified in VirtualBox** — behavior observed in VirtualBox with the command recorded.
- **Simulated** — illustrative only; not a platform result.
- **Placeholder** — temporary content not suitable as final product evidence.
- **Blocked** — a named external or host constraint prevents verification.

## Peripheral support: RTL-SDR and USB devices

Decision (2026-11-29): RTL-SDR support is an application-layer service on top of a small kernel USB foundation, not kernel DSP. The dongle is a USB bulk-IN device (RTL2832U plus a tuner) producing 8-bit IQ samples at roughly 1-3 Msps.

- Kernel: xHCI host controller driver, USB core (enumeration, endpoints), DMA-capable buffers, and capability-gated access that hands a device or endpoint to a user-space service.
- User-space service: the RTL-SDR driver (a port of `librtlsdr`, plain C) handles tuner, gain and sample-rate control, and streams samples to apps through a shared-memory ring. Control goes over the message channels, so an agent can retune the radio through the same service as any app. Decimation, FFT and demodulation stay in apps or libraries.
- Why: crashes stay out of the kernel, samples are only a data stream, and Linux users also run the dongle from user space (`libusb`). Testing under QEMU can use `-device usb-host`.
- Prerequisites not built yet: a general interrupt controller and timer layer (partly done), user mode with protected IPC, then the USB stack.

## Driver strategy (planned, 2026-11-29)

Requirement: modern device support (printing and scanning with an HP OfficeJet Pro 8025e, 3D graphics and video, sound, Wi-Fi, networking). Principle: the kernel exposes minimal, capability-gated hardware access and drivers run as user-space services, so a bad driver cannot take the kernel down. User mode and channel IPC (above) are the first building block.

Kernel foundations still to build: device discovery (device tree first, ACPI later), a general interrupt layer (GICv2 and GICv3, with interrupts deliverable to user-space driver threads), PCIe enumeration, capability-gated mapping of device MMIO into a driver's address space, DMA buffers with an IOMMU (SMMU) where present, shared memory between processes, and blocking waits with timeouts.

Order of work, each step testable in QEMU before real hardware:
1. virtio family (QEMU's paravirtual devices): block, net, gpu, sound, input. One transport, many devices; this unlocks storage, networking, graphics and audio drivers quickly.
2. Networking: virtio-net, then a TCP/IP stack (port a small permissively licensed one such as lwIP or smoltcp), DHCP, DNS, mDNS/DNS-SD, TLS. Everything above it (HTTP, IPP, eSCL, package fetching) is ordinary user-space code.
3. Printing and scanning: no vendor driver needed. Modern HP network printers speak IPP (driverless printing, AirPrint family: PWG-raster, URF, JPEG) and scan with eSCL (AirScan, HTTP and XML). So the stack is network plus an IPP client and an eSCL client plus a small raster renderer. To verify against the real OfficeJet Pro 8025e rather than assume: query its `/ipp/print`, `/eSCL/ScannerCapabilities` and mDNS records, and check which document formats and security settings it accepts. USB fallback needs an xHCI driver and IPP-over-USB.
4. USB: xHCI, hub, HID, mass storage, audio class, and the RTL-SDR service already planned.
5. Sound: virtio-snd, then Intel HDA and USB audio.
6. Graphics and video: virtio-gpu 2D scanout first (the framebuffer already works), then a software 3D renderer (a SwiftShader or llvmpipe-class rasteriser) and virtio-gpu 3D (virgl or Venus) for acceleration under QEMU. Video decode starts in software (dav1d, ffmpeg-class libraries); hardware decode comes later per GPU.
7. Wi-Fi: the hardest area and the one most dependent on the target hardware. Modern chips (Broadcom, Qualcomm, Intel, MediaTek) need proprietary firmware blobs and a full 802.11 MAC and WPA2/WPA3 stack. Plan: Ethernet and virtio-net first; a USB Wi-Fi adapter with a well-understood driver next (port from a BSD-licensed tree where possible, and respect firmware redistribution terms); an in-kernel-free supplicant ported from `wpa_supplicant`'s permissive option.

Open decision that changes the plan most: the hardware target. Virtual machines (QEMU, VirtualBox) need only virtio and standard devices. Bare-metal Apple Silicon would mean the Apple GPU, Wi-Fi and storage controllers, which are undocumented and took the Asahi Linux project years to reverse engineer; a generic ARM SystemReady PC or board, or an x86_64 machine, has far more documented, portable drivers. No driver work depends on this until step 1 is done.
