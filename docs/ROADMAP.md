# Caldera OS roadmap: what a "stock" desktop OS needs, and where Caldera is

Goal (set 2026-11-30): a complete, working, modern OS with the features and bundled apps people get stock with Ubuntu, Debian, Windows or macOS. This file is the honest inventory. Status is what has been built **and verified**, not what is planned.

Legend: **Done** built and tested; **Partial** works for a narrow case; **Not started**.
Everything below runs only on QEMU's ARM64 `virt` machine today. Nothing has run on VirtualBox or real hardware.

## 1. Kernel and platform
| Area | Status | Notes |
|---|---|---|
| UEFI boot, ARM64, GPT disk image | Done | QEMU only; no installer or recovery partitions yet |
| Exceptions, interrupts (GICv2/GICv3), timers | Done (QEMU only) | one CPU; the controller, serial port and timer interrupt are discovered from ACPI (MADT/SPCR/GTDT) or the device tree and a GICv3 is driven (`tools/test-gic.sh`: GICv2/GICv3 x ACPI/device tree); no MSI/ITS, no SMP |
| Physical memory, page tables, W^X, heap | Done | identity map only; no higher-half kernel, no swap, no demand paging, no memory-mapped files |
| Scheduler | Partial | preemptive round-robin, 8 tasks; no priorities, no SMP, no real-time classes |
| Locking, sleep/block with timeout | Partial | IRQ-masking locks (single CPU); no sleeping mutex, no SMP spinlocks |
| User mode (EL0), syscalls, capability IPC | Partial | 48 syscalls (`kernel/abi.h`: process, files, directories, cwd, rename, pipes, ptys, poll, IPC, clock, sockets v4/v6, window, shared memory, sysinfo/procinfo), 16 descriptors and 8 IPC handles per process, 2 MiB address space |
| Process model | Partial | static ELF64 executables loaded from the FAT disk; `spawn`/`wait`, argv, stdio inheritance, a process table, capability inheritance with no escalation, orphan reaping, fault containment. Still missing: fork, signals, user threads, shared memory, dynamic linking, environment variables, a larger address space (one 2 MiB window), job control |
| Wall clock (RTC at boot, CLOCK syscall, TIME right) | Done (QEMU only) | PL031 RTC only; no time zones, no leap seconds |
| Power management, suspend, SMP | Not started | |
| Security model (users, permissions, sandboxing, secure boot, disk encryption) | Not started | capabilities exist at the IPC level only |

## 2. Storage and filesystems
| Area | Status | Notes |
|---|---|---|
| Block layer, virtio-blk, GPT | Done | interrupt-driven; no NVMe, SATA/AHCI, USB mass storage |
| FAT32 read/write | Done | no journal, ASCII creation; verified against mtools |
| A native journaling filesystem (ext4/APFS/NTFS class) | Not started | |
| VFS layer, file descriptors, pipes | Partial | per-process descriptor tables over shared open-file objects (shared offsets on dup/inherit), files, directories, console, blocking pipes; one mounted volume only, no mount table, no device files, no permissions or symlinks |
| Disk encryption, snapshots, quotas | Not started | |

## 3. Networking
| Area | Status | Notes |
|---|---|---|
| virtio-net, ARP, IPv4, ICMP, UDP, DHCP, DNS (A), TCP | Done | verified against QEMU's DHCP/DNS and the host's TCP/UDP; no fragmentation, no congestion control |
| HTTP/1.1 client (plain HTTP) | Done | kernel parser plus a user program `fetch` (GET, chunked, -o file);  Content-Length, chunked, read-until-close; redirects and HTTPS are handled (rows below); no compression or keep-alive; verified against a real Python server |
| Window manager core (stacking, focus, move/resize state machine) | Partial | `kernel/gfx/wm.c`, host-tested; the compositor, virtio-gpu/virtio-input and a toolkit are still missing |
| A/B kernel slots with trial boots and rollback (loader + host tools) | Partial (QEMU only) | `docs/UPDATES.md`; staging from inside the guest needs ESP access (PCI) |
| Update key rotation and revocation | Done (QEMU only) | `docs/UPDATES.md`; no root-of-roots or threshold signing |
| Random numbers (`getrandom`, virtio-rng seed, never a weak fallback) | Done (QEMU only) | `docs/RANDOM.md`; no reseeding, no real-hardware RNG yet |
| TLS 1.3, certificate validation, trust store, HTTPS fetch | Partial (QEMU + host) | TLS 1.3 client (ChaCha20-Poly1305, X25519, ECDSA/RSA), X.509 chain validation, `fetch https://` with redirects; verified against OpenSSL, a Python server, a corrupting proxy and live sites. Missing: AES-GCM suites, revocation, a clock/NTP (dates are unchecked without /ETC/TIME), a TLS server, session resumption |
| NTP (SNTP client) | Done (QEMU; unauthenticated) | `ntp -s`; no NTS, no slewing |
| IPv6 | Partial | `kernel/net6.c`: link-local + SLAAC from router advertisements, neighbour discovery, ICMPv6 echo, UDP; verified against an independent Python script (`tests/net6_test.c`) and in QEMU (SLAAC address and a ping6 to the gateway). User space has `ping6`, IPv6 UDP sockets (`CALDERA_SOCK_UDP6`, `SENDTO6`/`RECVFROM6`) and `host -6` (a DNS query over IPv6), verified in QEMU (`tools/test-ipv6.sh`). TCP works over IPv6 too (`CONNECT6`, listening sockets accept either family, `nc` takes IPv6 addresses). `host -a` looks up AAAA records and `fetch` takes `http://[addr]:port/` URLs and falls back to an AAAA record when a name has no A record. Missing: RDNSS, https to IPv6 literals (certificates are checked by name), `update`/Tether with IPv6 URLs, DHCPv6, duplicate address detection, extension headers/fragments |
| mDNS/DNS-SD, DHCPv6, firewall, routing table | Not started | |
| Wi-Fi, Bluetooth, Ethernet drivers for real NICs | Not started | Wi-Fi needs vendor firmware and a full 802.11 + WPA stack |
| Sockets API for applications | Partial | descriptors from `socket`: TCP client and server (`connect`, `listen`/`accept` with one waiting connection, read/write/close) and UDP (`bind`, `sendto`, `recvfrom`) with per-socket timeouts, gated by a network right; 8 sockets system-wide. Still missing: a real accept backlog, `select`/poll, non-blocking mode, socket options, IPv6, raw sockets, per-process limits |
| Pseudo-terminals, Ctrl-C (interrupt = terminate), interactive Tether shell | Partial (QEMU only) | 2 ptys; console Ctrl-C and raw mode, window sizes, job control, real signals missing |
| `poll` (wait on several descriptors) | Done (QEMU only) | syscall 35; polls every 1 ms instead of waiting on many keys |
| Remote login (Tether, `docs/TETHER.md`), VPN, remote desktop | Partial | handshake, encrypted records and a non-interactive command channel work between the guest and an independent Python implementation (`docs/TETHER.md`); needs `poll`, a pty and signals for an interactive shell, then channels, file copy, rekeying |

## 4. Hardware drivers
| Area | Status | Notes |
|---|---|---|
| virtio: block, net, rng, input | Done | gpu, sound, console not started |
| PCIe enumeration, MSI | Partial (QEMU) | ECAM enumeration, BARs, capabilities and a virtio-PCI transport work (`pci.c`, `virtio_pci.c`); fixed QEMU ECAM address, no MSI, no bridges | |
| USB (xHCI, hubs, HID, mass storage, audio class) | Partial (QEMU only) | `kernel/arch/aarch64/xhci.c` + `kernel/usb_hid.c`: xHCI on PCI, root-port enumeration, HID keyboards, mice and absolute pointers (boot protocol / QEMU tablet layout) feeding the desktop; verified by `tools/test-usb.sh`. Mass storage (bulk-only transport, SCSI READ/WRITE(10)) works for one 512-byte-sector device (`tools/test-usb-storage.sh`). Hot-plug of root-port devices works (`tools/test-usb-hotplug.sh`). USB 2 hubs work for devices present at start-up (`tools/test-usb-hub.sh`). Missing: hot-plug behind a hub, hub interrupts/status-change polling, interrupts, user-space access to the stick, UAS, other classes (audio, printers), proper HID report-descriptor parsing, real-hardware DMA coherency, USB 3 (SuperSpeed) specifics |
| Graphics: framebuffer only | Partial | no GPU acceleration, no 3D, no video decode, no mode setting |
| Audio, camera, touch, sensors, battery, backlight | Not started | |
| Printers and scanners (IPP/eSCL for the OfficeJet Pro 8025e) | Not started | needs HTTP (this step), mDNS, raster rendering |

## 5. Graphical shell and desktop
| Area | Status | Notes |
|---|---|---|
| 2D drawing library and a static desktop preview | Partial | `kernel/gfx/` (clipped fills, blends, rings, text in an original 5x7 font) drawing the Caldera scene on the UEFI framebuffer; composed after the moodboard in `docs/design/caldera-moodboard.png` (the design target): geothermal wallpaper, top bar, Vault/Field/Climate sample windows, command dock; verified by a host test (fuzzed with canaries) and a real QEMU screendump (`tools/screenshot-arm64.sh`). It is a picture: no window system, no compositor, no input devices, no GPU |
| Compositor, window manager, input handling, user-space windows | Partial (QEMU only) | `kernel/gfx/compositor.c` + `wm.c` + `kernel/input_core.c` + virtio-input (keyboard, tablet, mouse), verified by injected input in QEMU (`tools/test-input.sh`); user-space windows (`WINDOW` syscall, shared-memory pictures, `kernel/gfx/winsrv.c`), USB HID (`xhci.c`, `usb_hid.c`), US layout and key repeat are done; missing: other key layouts, gestures, GPU, vsync, and the compositor is still in the kernel (`docs/INPUT.md`) |
| Fonts, text shaping and rendering, internationalisation, input methods | Not started | |
| Toolkit / app framework (and the planned Swift SDK) | Partial | `user/gui.c` widget toolkit (labels, buttons, check boxes, sliders, text, Tab focus) and `user/gdemo.c`; no layout engine, lists, menus or Swift SDK (`docs/APP_GAP_ANALYSIS.md`) |
| Notifications, settings, lock screen, accessibility (screen reader, magnifier) | Not started | |
| Package manager | Partial (QEMU only) | `/BIN/PKG.ELF`: install/list/info/verify/remove of signed `.cap` packages (format in `kernel/pkg.h`: Ed25519-signed manifest binding every file's SHA-256 and size; trusted keys in `/ETC/PKG.KEY`; staged install into `/APPS/NAME` and swapped in by rename; upgrades keep one version, downgrades and same-version installs are refused; the record `/ETC/PKG/NAME.REC` is the signed manifest that was installed). Host: 9 003 vectors against an independent Python reference + hand boundary cases, mutants in `tools/mutations/pkg.json`; QEMU (`tools/test-pkg.sh`): 8 kinds of refusal, install/upgrade/downgrade/verify/modify/remove driven from the desktop terminal with screenshots, disk compared with mtools. **Not done:** no dependencies, no network fetch (`pkg` installs a file; `update` fetches), a launcher that starts packages with their signed capabilities (`pkg run`, `/BIN/LAUNCH.ELF`, `tools/test-launch.sh`), no app store or catalogue, no uninstall of per-app data, `.cap` vs `.cpk` naming not settled (gap analysis open question 3) |
| Installer | Partial (QEMU only) | GPT writer, FAT32 formatter and a system-copy engine (`kernel/gptw.c`, `fatfmt.c`, `install.c`) with an independent checker and mtools; an installer program (`/BIN/INSTALL.ELF`, syscall 48, `CALDERA_CAP_INSTALL`: choose a blank disk, type ERASE, progress, completion); the installed disk **boots on its own** in QEMU (`tools/test-install-ui.sh`, `test-install-boot.sh`). A/B slots and BOOT.CFG on the new ESP (`tools/test-install-slots.sh`) and a first-run setup assistant (`/BIN/SETUP.ELF`, `tools/test-setup.sh`). Not done: partition-size choices, hardware disks (only virtio), upgrade-in-place |
| First-run setup, app store | Not started | |
| Updates | Partial | `update check/apply/status/rollback/auto`: signed-manifest design (`docs/UPDATES.md`), SHA-256 verification, staged apply with journal and rollback, manual and automatic modes over plain HTTP; signed manifests (Ed25519) required when `/ETC/UPDATE.KEY` is installed; **no HTTPS/GitHub direct pull (no TLS), no key rotation, user-space files only (no kernel/boot-loader updates)** |

## 6. Stock applications
| App class | Status |
|---|---|
| Terminal and shell, core command-line tools (coreutils, grep, ssh, curl) | Partial | a shell (pipes, redirection, `&&`/`||`, variables, scripts, interactive mode over the UART with line editing) and thirty-one utilities (`update nc host fetch httpd sleep uptime` and `echo cat ls wc mkdir rm cp grep head pwd tail sort uniq touch mv tee find tr cut seq basename dirname sed diff`); control flow (`if`/`elif`/`else`, `while`, `for`, `break`/`continue`, `test`/`[`, integer `let`) plus `$(...)` command substitution and `*`/`?` globbing, but no functions, `case`, background jobs, history, `awk`, `patch`, `ssh`; no graphical terminal |
| File manager | Partial (QEMU) | `user/files.c`: browse, select, open folders, scroll, rename, new folder, delete; verified against the disk image by `tools/test-files.sh`. No copy/move between folders, no opening files, no drag and drop, no icons or previews |
| Web browser (an engine is a multi-year project by itself; porting WebKit/Chromium/Gecko needs most of sections 1-5 first) | Not started |
| Text editor | Partial (QEMU) | `user/edit.c`: ASCII text up to 64 KiB, cursor movement, mouse, scrolling, save; the saved file is checked byte for byte against an independent reference model (`tools/test-edit.sh`). No selection, clipboard, search, undo or Unicode. |
| Office suite, PDF viewer, image viewer, media player | Not started |
| Mail, calendar, contacts, messaging | Not started |
| Settings | Partial (QEMU) | `user/settings.c`: time zone (applied through `tz`, remembered in `/ETC/TZ`), About, a Network page that cannot show addresses yet because the desktop session does not run the network service; nothing else is configurable because nothing else exists to configure (`tools/test-settings.sh`) |
| Terminal | Partial (QEMU) | `user/term.c`: 80x24 text grid on a pty running `sh`, scrollback, Ctrl-C; no arrow keys, colours, resize or copy/paste (`tools/test-term.sh`) |
| Calculator | Partial (QEMU) | `user/calc.c`: exact fixed-point decimal arithmetic checked against an independent Python reference; no scientific functions (no floating point at EL0) (`tools/test-calc.sh`) |
| System monitor | Partial (QEMU) | `user/mon.c`: processes, memory, uptime, sorting; no kill, no CPU accounting (`tools/test-mon.sh`) |
| Screenshot | Partial (QEMU) | `user/shot.c` + the `SNAPSHOT`/`READ` syscalls: whole-desktop PNG, pixel-identical to QEMU's own screendump (`tools/test-shot.sh`); no region or window capture, no keyboard shortcut, no clipboard |
| Image viewer | Partial (QEMU) | `user/view.c`: PNG only, shrink-to-fit, folder browsing (`tools/test-view.sh`); no zoom or pan, no other formats |
| Backup | Not started | |
| Developer tools: compiler/toolchain, debugger, package build system | Not started (the planned Codex, Claude and OpenCode desktop apps are Electron/native apps and need a browser-class runtime) |

## 7. Why this is a long road, honestly
A general-purpose OS is the product of many layers that each took large teams years: the kernel, drivers for thousands of devices, a filesystem, a network stack with security, a GPU stack, a UI toolkit, and applications. The fastest credible path is not to rewrite everything but to reach a point where mature open-source software can run: a POSIX-style process model and libc, a VFS, sockets, an ELF loader, and then port existing userland (a shell, coreutils, a C library such as musl, networking and TLS libraries) and eventually a browser engine. That is the ordering below.

## 8. Dependency-ordered next steps
1. **Network completeness:** HTTP client (done, plain HTTP), TLS 1.3 with certificate validation, mDNS, IPv6; sockets as a user-space service.
2. **Process model:** (spawn, wait and an ELF loader are done) remaining: file-descriptor syscalls and a VFS, pipes, shared memory, signals, user threads, a larger address space, argv and environment.
3. **A fuller libc** (the small one exists: strings, memory, `printf`; port musl next), a shell with pipelines and scripts, more coreutils, then a native filesystem.
4. **Device foundations:** device tree/ACPI (interrupt controller, UART, timer and PCI window discovered; the rest not), PCIe, GICv3 (done in QEMU), interrupt-driven virtio-net, USB (xHCI + HID + mass storage), virtio-gpu/sound/input.
5. **Graphics stack:** a compositor, fonts and text rendering, an app toolkit, window management, the desktop shell.
6. **Applications:** file manager, terminal, editor, settings; then the browser engine port; then media, office and mail.
7. **Hardware targets:** virtio over PCI is now the transport for every device and is tested on a QEMU machine without any virtio-mmio device (`tools/test-pci.sh`); the interrupt controller (GICv2 or GICv3), PL011 and timer interrupt are now discovered from ACPI or the device tree (`tools/test-gic.sh`); still open for VirtualBox/real hardware: GICv3 ITS (MSI works on a GICv2 through GICv2m: `tools/test-pci.sh`), real SMP scheduling (secondary processors start and park: `tools/test-smp.sh`), other serial ports and the RTC address from the tables, the virtio-mmio window (QEMU only), real storage/network/USB controller drivers, and then the hardware choice itself.
8. **System services:** users and permissions, updates, package manager, installer, backup, power management, SMP.

Progress against this file is updated in `MILESTONES.md` and `CHANGELOG.md` as work lands.
