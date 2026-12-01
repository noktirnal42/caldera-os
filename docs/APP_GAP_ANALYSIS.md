# Caldera OS: application and system-component gap analysis

**Status: analysis, written against `main` at commit 6aa3984. Nothing here is implemented by this file.** It compares what a production OS (macOS first; Ubuntu and Windows where they differ) ships with what Caldera has, and orders the work needed to close every gap. Everything about Caldera's current state comes from reading the repository (docs, `kernel/abi.h`, `user/*.c`, kernel and tool sources); I did not run builds or tests, so "exists" means "the repo's own docs and tests claim it and the source is present", not "I re-verified it". Everything runs on QEMU ARM64 `virt` only; nothing has run on VirtualBox or real hardware.

Status words: **exists** (works for its stated case, verified by the repo's tests), **partial** (works for a narrow case, or only the engine without the product), **missing** (nothing in the tree).

## Summary (one page)

**What Caldera is today.** A from-scratch ARM64 UEFI kernel with EL0 processes (47 syscalls, 6 capability flags), FAT32 + VFS, pipes/ptys/`poll`, an IPv4/IPv6 stack with TCP, TLS 1.3 client, signed A/B updates, a wall clock with time zones, a software compositor with a window-manager core, a user-space window protocol with shared-memory pictures, a widget toolkit, USB HID, a shell and about 40 command-line programs. **It has zero graphical applications.** The Vault, Field and Climate windows are static drawings inside the kernel; the only user-space GUI program is the `gdemo` test fixture.

**The inventory** (section 1) lists 169 items across 15 categories: 3 exist, 36 are partial, 130 are missing. 88 of them can be started now in C against the existing ABI (64 outright, 24 after a small named kernel/ABI addition); 81 must wait for a named blocker (B1 to B16, section 2.3). The blockers gating the most rows are: B13 (21), B1 (19), B9 (17), B4 (16), B2 (11).

**The five findings that matter most**

1. **The ceiling is the process model, not the toolkit.** A program gets one 2 MiB window (image, bss, 8 KiB stack), no heap syscall, no floating point (traps at EL0), no threads, no environment, no `rename`, no timestamps; at most 8 processes, 8 windows (2 per process, 640x480 maximum) and one ASCII 5x7 bitmap font. First-party apps written today will work, but they will be small and will need rework when the process model grows.
2. **Almost everything service-shaped waits on one kernel feature: IPC v2** (handle passing, named endpoints, shared buffers, wait-on-many). Today channels are wired by the kernel at spawn and cannot be passed, so no user-space daemon can be discovered by an app, the compositor and network stack cannot leave the kernel, and clipboard, notifications and drag and drop have no home.
3. **Caldera has the hard parts of a secure update story but no app model.** Signed manifests, key rotation, A/B kernel slots and loader self-update exist; there is no bundle format, no per-app identity, no uninstall, and `exec` verifies nothing. The `BUNDLED-REMOVABLE` and `OPTIONAL-INSTALLABLE` classes cannot exist until the manifest is split into components (section 2.4).
4. **The minimum daily-use desktop is eight small apps plus a session shell** (Terminal, Vault, editor, Climate, image viewer, calculator, activity monitor, screenshot; section 4.3). All eight are buildable now in C or after a small named kernel addition (the image viewer and screenshot also need the new compression and image library). A *mainstream* daily driver additionally needs a web browser, mail, calendar, PDF and office-class apps, which sit behind B1, B2, B5, B10, B15 and years of work.
5. **Swift should not be the first language.** C for first-party apps and the toolkit, Rust `no_std` as an option for hostile-input daemons, a small scripting VM later; Swift is gated on FP/NEON, a heap, threads/TLS, bundles and a text stack (section 5).

### Counts

| Layer | BUNDLED-ESSENTIAL | BUNDLED-REMOVABLE | OPTIONAL-INSTALLABLE | Total |
|---|---|---|---|---|
| kernel (K) | 14 | 0 | 0 | 14 |
| kernel-service (KS) | 29 | 0 | 0 | 29 |
| daemon (D) | 23 | 7 | 10 | 40 |
| library (L) | 18 | 2 | 3 | 23 |
| application (A) | 21 | 24 | 18 | 63 |
| **total** | 105 | 33 | 31 | 169 |

Kernel (K) and kernel-service (KS) rows are always BUNDLED-ESSENTIAL: they are part of the signed kernel image or loaded by it.

| Layer | NOW | NOW+k | WAIT | Total |
|---|---|---|---|---|
| kernel (K) | 9 | 0 | 5 | 14 |
| kernel-service (KS) | 14 | 1 | 14 | 29 |
| daemon (D) | 7 | 9 | 24 | 40 |
| library (L) | 10 | 1 | 12 | 23 |
| application (A) | 24 | 13 | 26 | 63 |
| **total** | 64 | 24 | 81 | 169 |

`NOW` = writable now against the current ABI and the in-tree 2D library/toolkit. `NOW+k` = the same, after one small additive kernel/ABI change that is named in the row. `WAIT` = needs a subsystem, runtime or policy that does not exist yet (blocker named).

| Category | exists | partial | missing | Items |
|---|---|---|---|---|
| 1. System and utilities | 0 | 3 | 14 | 17 |
| 2. Desktop shell | 0 | 7 | 11 | 18 |
| 3. Productivity | 0 | 0 | 14 | 14 |
| 4. Media | 0 | 0 | 10 | 10 |
| 5. Communication | 0 | 0 | 5 | 5 |
| 6. Developer tools | 0 | 2 | 11 | 13 |
| 7. Security and privacy | 0 | 4 | 9 | 13 |
| 8. Accessibility | 0 | 1 | 8 | 9 |
| 9. Networking and sharing | 3 | 5 | 9 | 17 |
| 10. Cloud and sync | 0 | 0 | 3 | 3 |
| 11. Backup and restore | 0 | 1 | 3 | 4 |
| 12. Printing and scanning | 0 | 0 | 5 | 5 |
| 13. Fonts, input methods, localisation | 0 | 1 | 8 | 9 |
| 14. System services and daemons | 0 | 4 | 12 | 16 |
| 15. Kernel and platform foundations (detail in section 3) | 0 | 8 | 8 | 16 |
| **total** | 3 | 36 | 130 | 169 |

### The 10 highest-leverage next steps

| # | Step | Size | Unlocks |
|---|---|---|---|
| 1 | Raise the hard limits (8 processes, 8 windows, 2 per process, 640x480, 16 fds) and add the desktop-enabling syscalls: `rename`, mtime in `stat`, procinfo/sysinfo, window roles (bar, dock, popup, modal), scroll/focus/close events, pty window size | M | every first-party app; Vault, Terminal, the shell UI |
| 2 | FP/NEON for user programs (lazy save/restore) and a per-process heap: anonymous `mmap`/`brk` over a larger user address space | L | libm, image and font code, Lua-class VMs, JS, PDF, Swift, large files |
| 3 | `libz`-class inflate/deflate, then PNG and baseline JPEG decoders (integer IDCT is enough), each checked against Python zlib/Pillow | M | image viewer, screenshots, icons, assets, printing, Quick Look |
| 4 | The eight-app minimum desktop on toolkit v2 (lists, scrolling, multi-line text, menus, dialogs) | L | dogfooding; the first honest "daily use" claim |
| 5 | A real service manager (grow `init` into a launchd class), `logd`, settings store, crash reporter | M | updates as a service, diagnostics, every later daemon |
| 6 | IPC v2: handle transfer, named endpoints, shared buffers, `poll` over channels and windows | L | compositor and `netd` in user space, clipboard, notifications, audio server, search |
| 7 | App bundle format (`.capp`) with a signed manifest, manifest-declared capabilities and install/uninstall, built on the existing update-manifest parser and trust sets | L | removable/optional apps, third-party apps, Swift packaging, Launch Services |
| 8 | Identity, permissions and a native journaled filesystem (users, owners, per-resource capabilities, snapshots, rename, xattrs) | XL | privacy model, keychain, FileVault-class encryption, Time-Machine-class backup, Spotlight change events |
| 9 | Outline-font rasteriser plus a bundled font set (NOW), then shaping, bidi and IME (WAIT) | L then XL | every non-ASCII user, accessibility text sizing, browser, documents |
| 10 | Move the compositor, then the network stack, out of the kernel (after step 6), using the existing host and QEMU tests as the regression oracle | L each | crash isolation, per-app endpoint policy, firewall, GPU work, smaller kernel (staged image cap is 512 KiB) |

Cross-cutting decisions that gate hardware work are in section 7 (hardware target, licences, naming).

---

## 0. Method, evidence, and where the repo disagrees with itself

Read for this analysis: `docs/ROADMAP.md`, `HANDOFF.md`, `CHANGELOG.md`, `docs/ARCHITECTURE.md`, `docs/APP_BUNDLE.md`, `docs/UPDATES.md`, `docs/INPUT.md`, `CALDERA_DESIGN_SYSTEM.md`, `docs/SWIFT_SUPPORT.md`, `docs/AGENT_CONTROL.md`, `docs/IDENTITY.md`, `docs/TETHER.md`, `docs/RELEASES.md`, `kernel/abi.h`, the `user/` and `kernel/gfx/` sources, the build scripts and the list of tests. Where a document and the code disagree, the code (mainly `kernel/abi.h`) wins. Disagreements found, which were corrected in the commit that follows this analysis (the table records what they said):

| Document | Says | Code shows |
|---|---|---|
| `docs/ROADMAP.md` sec. 1 | 32 syscalls, 16 descriptors | `kernel/abi.h` defines syscall numbers 1 to 45 (47 syscalls); `HANDOFF.md` says 33 |
| `docs/ROADMAP.md` sec. 5 | toolkit "Not started"; compositor lacks "user-space windows/clients, a toolkit, USB HID" | `WINDOW` syscall (40), `user/gui.c`, `xhci.c`/`usb_hid.c` exist (CHANGELOG 2026-12-01) |
| `docs/ROADMAP.md` sec. 3 | HTTP "no redirects ... or TLS" | redirects, TLS 1.3 and HTTPS fetch exist (CHANGELOG, `docs/UPDATES.md`) |
| `docs/SWIFT_SUPPORT.md` | "no user process model, syscall ABI, IPC, compositor, or SDK"; custom `x86_64-unknown-none` target | all of those exist except an SDK; primary target is AArch64 |
| `docs/ARCHITECTURE.md` | `services/`, `shell/`, `apps/`, `sdk/`, `agent/` directories; x86_64 loader | none of those directories exist; the tree is `bootloader kernel user tools tests docs site` and the target is AArch64 |
| `docs/IDENTITY.md` | package format `.cpk`; Desktop "not started" | `docs/SWIFT_SUPPORT.md` says `.capp`; a compositor and live desktop exist. The two package names conflict (section 5.4 proposes a split) |
| `docs/UPDATES.md` | kernel A/B "not yet end to end from inside the running system" and, a few lines later, "In-guest staging (done)" | the later text and `tools/test-kernel-update.sh` describe the finished chain |

Sizes used in this document are relative, not calendar estimates: **S** = under about 1,000 lines including tests; **M** = 1,000 to 4,000; **L** = 4,000 to 15,000 or one subsystem with a new test oracle; **XL** = more than that, or several coupled subsystems. Hardware debugging time is excluded.

---

## 1. Inventory of the stock OS and Caldera's status

**Legend.**
Layer: **K** kernel; **KS** kernel-service (driver, filesystem, network stack, compositor while it sits in the kernel); **D** system daemon (user-space service); **L** library or framework; **A** application.
Interface: CLI, TUI, GUI, SVC (background service), "library", "kernel API"; several are joined with `+`.
Build: `NOW`, `NOW+k: <what>`, `WAIT: <blockers>` as defined above; blockers are in the table in section 2.3.
Dist: **E** BUNDLED-ESSENTIAL, **R** BUNDLED-REMOVABLE, **O** OPTIONAL-INSTALLABLE (rules in section 2.4).
Where an item has several parts (for example Spotlight is a daemon, a library and an app) the row is classified by its dominant part and the rest is noted in the cell.
For rows whose status is `exists` or `partial`, `NOW` means "extend it in place". For kernel rows (category 15) `NOW` means "implementable in C in this tree and not blocked by another subsystem", regardless of size. Capability and syscall names that are not in `kernel/abi.h` (for example `CAP_DISK`, `CAP_SCREEN`, `procinfo`) are proposals, not existing interfaces.

### 1. System and utilities

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| SYS01 | Terminal emulator (Terminal) | **missing**: pty pair (`openpty`, 2 ptys, Ctrl-C hook) and `sh -i` exist; no VT parser, no window size/termios, no GUI terminal | A | GUI | NOW+k: pty window size, more ptys | E |
| SYS02 | Shell (zsh) | **partial**: `user/sh.c`: pipes, redirection, and/or lists (`&&`), if/while/for, `$(...)`, globbing, scripts; no functions, `case`, jobs, history, env vars | A | CLI+TUI | NOW | E |
| SYS03 | Core CLI tools (coreutils/BSD) | **partial**: about 39 programs (ls cat cp mv rm grep sed diff sort find ...); no chmod, ln, ps, df, du, env, xargs, awk, tar, less, stat, od, which | A | CLI | NOW | E |
| SYS04 | Compression library (zlib class) | **missing**: no inflate or deflate anywhere in the tree | L | library | NOW | E |
| SYS05 | Archive Utility (tar, gzip, zip) | **missing**: nothing; needs SYS04 | A | CLI+GUI | NOW | R |
| SYS06 | File manager (Finder; Caldera's Vault) | **missing**: only a static sample window drawn by the compositor; no rename syscall (`mv` is copy+remove), `stat` has size and is_dir only | A | GUI | NOW+k: rename, mtime in stat | E |
| SYS07 | Activity Monitor (`ps`, `top`) | **missing**: no process-list or memory-statistics syscall (only GETPID and KILL of own children) | A | GUI+CLI | NOW+k: procinfo/meminfo syscalls | R |
| SYS08 | Disk Utility (partition, format, verify) | **missing**: GPT parser and FAT checker exist but only in the kernel/host tests; programs cannot reach raw blocks | A | GUI+CLI | NOW+k: CAP_DISK raw block syscalls | E |
| SYS09 | Console (log viewer) | **missing**: kernel and program output goes to the UART (`DEBUG_PRINT`, needs CAP_DEBUG); no log store (see SVC02) | A | GUI+CLI | NOW | R |
| SYS10 | System Information / About | **missing**: no sysinfo syscall; version is known only from the update manifest | A | GUI+CLI | NOW+k: sysinfo syscall | R |
| SYS11 | Calculator | **missing**: nothing; shell has integer `let`. Floating point is unavailable to programs today (KRN02) | A | GUI | NOW | R |
| SYS12 | Screenshot (screencapture) | **missing**: screenshots are taken from the host via QEMU QMP (`tools/qemu_input.py`, `tools/screenshot-arm64.sh`); no in-guest capture API | A | GUI+CLI | NOW+k: CAP_SCREEN capture, needs SYS04 for PNG | R |
| SYS13 | TUI text editor (nano/vi class) | **missing**: no editor of any kind; authoring is `echo > file` | A | TUI | NOW | E |
| SYS14 | Pager and help (less, man) | **missing**: no pager; no on-disk documentation | A | CLI+TUI | NOW | E |
| SYS15 | Installer and Setup Assistant | **missing**: disk images are built on the host (`tools/make_gpt.py`, `package-arm64-gpt.sh`); design target only (moodboard 'Install Caldera') | A | GUI | NOW+k: CAP_DISK write, GPT writer and FAT format in C | E |
| SYS16 | Recovery environment (Recovery, Safe Mode) | **missing**: building blocks exist: A/B kernel slots, trial boots, `update rollback`; no recovery image, partition or UI | A | GUI+TUI | NOW+k: recovery slot/boot flag, CAP_DISK | E |
| SYS17 | Software Update UI | **partial**: `update` CLI (check, apply, status, rollback, auto) works over HTTP(S); boot-time auto check; no UI, no notification, no schedule | A | GUI+CLI | NOW | E |

### 2. Desktop shell

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| SHL01 | Window server / compositor (WindowServer) | **partial**: in the kernel (`kernel/gfx/compositor.c`, `winsrv.c`, `compositor_task.c`); software, 8 windows, 2 per process, 640x480 max, no GPU, no vsync | KS | SVC | WAIT: B9 (to leave the kernel), B8 | E |
| SHL02 | Window manager (stacking, focus, move/resize, tiling) | **partial**: `kernel/gfx/wm.c`: stacking, focus, hit-test (title, body, close, minimise, resize corner), drag/resize, Alt-Tab, tiling; host-tested. No spaces, fullscreen or snapping found | KS | SVC | NOW | E |
| SHL03 | Menu bar / status area (Strata top bar) | **partial**: drawn statically in `kernel/gfx/desktop.c` with real clock and glyphs; not an app, no menus, no status items | A | GUI | NOW+k: window roles (bar, always-on-top) | E |
| SHL04 | Dock / launcher (Command) | **partial**: static dock; tiles 1, 2, 7 raise sample windows; cannot launch programs (gdemo is started by the test harness) | A | GUI | NOW+k: window roles, launch service (SVC01) | E |
| SHL05 | Widget toolkit (AppKit analogue) | **partial**: `user/gui.c`: label, button, check, slider, single-line text box, Tab focus; 16 widgets, 40-char text, explicit rectangles, host-tested. No lists, scroll, menus, tabs, multi-line text, layout | L | library | NOW | E |
| SHL06 | Standard dialogs, menus, open/save panels, tooltips | **missing**: no popup windows, no modal sheets, no panels | L | library | NOW+k: popup/modal window roles | E |
| SHL07 | Notification Center / banners | **missing**: no service; no way for one process to show UI in another's session | D | SVC+GUI | WAIT: B9 | E |
| SHL08 | Control Center / quick settings (Climate) | **missing**: 'Climate' is a static sample window | A | GUI | WAIT: B9 (and the SVC03 settings store) | E |
| SHL09 | Login window and lock screen | **missing**: no accounts; desktop appears at boot | A | GUI | WAIT: B4 | E |
| SHL10 | Wallpaper, screen saver, live wallpaper | **partial**: procedural still wallpaper in `kernel/gfx/wallpaper.c`; no animation, no user image, no idle detection | L | library+GUI | NOW | R |
| SHL11 | Cursor set and themes | **partial**: one software arrow; moodboard needs I-beam, hand, resize, working ring, not-allowed, high-contrast | KS | SVC | NOW | E |
| SHL12 | Motion system (window and state animation) | **missing**: none; design system calls for 'pressure, release, settling'; no vsync or frame clock | KS | SVC | NOW | E |
| SHL13 | Spaces, Mission Control, fullscreen | **missing**: wm has tiling and focus cycling only | KS | SVC+GUI | NOW | E |
| SHL14 | Clipboard (pasteboard) | **missing**: docs/INPUT.md: no clipboard; no cross-process data channel | D | SVC | NOW+k: interim kernel clipboard syscall, then B9 service | E |
| SHL15 | Drag and drop | **missing**: none | L | library+SVC | WAIT: B9 | E |
| SHL16 | Display settings, multi-display, HiDPI | **missing**: fixed UEFI GOP framebuffer, one display, 1x scaling | KS | SVC | WAIT: B8 | E |
| SHL17 | Boot splash, boot picker, boot artwork | **missing**: moodboard boot screens not started | K | SVC | NOW | E |
| SHL18 | Window roles and app lifecycle (hide, force quit, login items) | **missing**: windows are plain; process kill exists only for own children | D | SVC | NOW+k: window roles, killable-by-session cap | E |

### 3. Productivity

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| PRD01 | Text editor (TextEdit class, plain text) | **missing**: none | A | GUI | NOW | R |
| PRD02 | Word processor (Pages) | **missing**: none | A | GUI | WAIT: B1, B15 | O |
| PRD03 | Spreadsheet (Numbers) | **missing**: none; needs FP (KRN02) | A | GUI | WAIT: B1, B2, B15 | O |
| PRD04 | Presentations (Keynote) | **missing**: none | A | GUI | WAIT: B1, B8, B15 | O |
| PRD05 | PDF viewer and markup (Preview) | **missing**: none; PDF needs fonts, FP, large memory | A | GUI | WAIT: B1, B2, B15 | R |
| PRD06 | Calendar | **missing**: none. Time zones, DST and leap seconds exist in the kernel (`tz.c`, `CLOCK` syscall), which is the hard part for local events | A | GUI | NOW | R |
| PRD07 | Contacts | **missing**: none | A | GUI+SVC | NOW | R |
| PRD08 | Reminders | **missing**: none | A | GUI | NOW | R |
| PRD09 | Notes | **missing**: none | A | GUI | NOW | R |
| PRD10 | Clock (world clock, timer, alarm) | **missing**: `date` and the top-bar clock exist; no app | A | GUI | NOW | R |
| PRD11 | Reader (Field's reading half, Books) | **missing**: 'Field' is a static sample window; needs text layout | A | GUI | WAIT: B1, B15 | R |
| PRD12 | Dictionary and Translate | **missing**: none | A | GUI | WAIT: B1, B16 | O |
| PRD13 | Maps and location | **missing**: none; no location source, no tile renderer | A | GUI | WAIT: B5 or B8, B16 | O |
| PRD14 | Weather | **missing**: none; HTTPS fetch exists | A | GUI | NOW | O |

### 4. Media

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| MED01 | Image codec library (PNG, JPEG, GIF, WebP) | **missing**: none (tests use Python Pillow on the host only) | L | library | NOW | E |
| MED02 | Image viewer (Preview, Quick Look image) | **missing**: none | A | GUI | NOW | R |
| MED03 | Photos (library, albums, editing) | **missing**: none | A | GUI | WAIT: B2, B12, B1 | O |
| MED04 | Audio drivers (virtio-snd, HDA, USB audio) | **missing**: no sound device of any kind; the top-bar sound glyph is decoration | KS | SVC | NOW | E |
| MED05 | Audio server and mixer (CoreAudio) | **missing**: none | D | SVC | WAIT: B7, B9 | E |
| MED06 | Music player | **missing**: none | A | GUI | WAIT: B6, B7 | R |
| MED07 | Video player (QuickTime) | **missing**: none | A | GUI | WAIT: B6, B7, B8 | R |
| MED08 | Camera capture (Photo Booth) | **missing**: none; USB video class not implemented | A | GUI | WAIT: B13, B6 | O |
| MED09 | Screen recording | **missing**: none | A | GUI+CLI | WAIT: B6, SYS12 | R |
| MED10 | Color management (ColorSync) | **missing**: all colour is raw sRGB-ish 0xRRGGBB | L | library | WAIT: B8 | E |

### 5. Communication

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| COM01 | Mail | **missing**: none. TLS 1.3 client exists but only the ChaCha20-Poly1305 suite; no IMAP/SMTP; HTML mail needs B5 | A | GUI | WAIT: B1, B14, B15 | R |
| COM02 | Messages / chat | **missing**: none | A | GUI | WAIT: B1, B4, B16 | O |
| COM03 | Video calls (FaceTime) | **missing**: none | A | GUI | WAIT: B6, B7, B13 | O |
| COM04 | Internet accounts framework | **missing**: none; update trust keys are the only 'accounts' | D | SVC+GUI | WAIT: B4, B16 | E |
| COM05 | Agent workspace apps (Codex, Claude, OpenCode; docs/APP_BUNDLE.md) | **missing**: planned only; licensing and redistribution undecided; may need a browser-class runtime | A | GUI | WAIT: B5 or B11, B1, B14, B16 | O |

### 6. Developer tools

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| DEV01 | C library (libc) | **partial**: `user/libc.c`: ~73 lines (str*, mem*, atoi, printf); no malloc, stdio, strtod, time, qsort, setjmp, locale, errno | L | library | NOW | E |
| DEV02 | Math, floating point (libm) | **missing**: FP/SIMD traps at EL0 (`CPACR_EL1.FPEN=01`, process_kernel.c); kernel and programs built `-mgeneral-regs-only` | L | library | WAIT: B2 (FP/NEON enable, lazy save) | E |
| DEV03 | Dynamic linker and shared libraries (dyld) | **missing**: ELF loader accepts static ET_EXEC only, 8 segments, no dynamic linker (kernel/elf.h) | L | library | WAIT: B2, B3 | E |
| DEV04 | On-device compiler/assembler/linker | **missing**: none; builds are host-side clang + ld.lld | A | CLI | WAIT: B2, B12 | O |
| DEV05 | Debugger (lldb) and tracing | **missing**: no debug-attach or ptrace-like interface; fault info (ESR/FAR/ELR) is kept in the process struct only | A | CLI+TUI | WAIT: B10, KRN16 | O |
| DEV06 | Profiler (Instruments, perf) | **missing**: none; no PMU access | A | CLI+GUI | WAIT: B13, B10 | O |
| DEV07 | Version control (git) | **missing**: none; git itself is GPL (optional package only, docs/IDENTITY.md). A minimal own client needs zlib, SHA-1, memory | A | CLI | WAIT: B2 | O |
| DEV08 | Package/bundle tooling (install, remove, verify) | **partial**: `update` already verifies signed manifests, stages and journals file swaps; no bundle format, no uninstall, no per-app state | D | CLI+SVC | NOW+k: rename, directory ops | E |
| DEV09 | SDK, build system, IDE (Xcode, SwiftPM) | **missing**: host-only build scripts; no `libcaldera` headers packaged; SWIFT_SUPPORT.md is a plan | L | CLI+GUI | WAIT: B11, B2, B3 | O |
| DEV10 | Scripting runtime (Python/Lua class) | **missing**: only `sh`; Lua-class VM is small enough but needs libc growth and FP | L | CLI | WAIT: B2 | O |
| DEV11 | Binary utilities (od, strings, nm, objdump) | **missing**: none | A | CLI | NOW | O |
| DEV12 | Agent control service (agentd, MCP bridge; docs/AGENT_CONTROL.md) | **missing**: architecture proposal only | D | SVC | WAIT: B4, B9 | R |
| DEV13 | Swift runtime, stdlib and Foundation subset | **missing**: plan only; SWIFT_SUPPORT.md still describes an x86_64 target and 'no process model' (stale) | L | library | WAIT: B11, B2, B10 | O |

### 7. Security and privacy

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| SEC01 | Accounts, login, groups, user switching | **missing**: single implicit user; no credentials; processes have a pid and capability flags only | KS | SVC | WAIT: B4 | E |
| SEC02 | File permissions, ownership, ACLs | **missing**: FAT32 has none; VFS has no mode bits; any process can open any path | KS | SVC | WAIT: B12, B4 | E |
| SEC03 | Sandbox, entitlements, consent (App Sandbox, TCC) | **partial**: 6 coarse process flags `CALDERA_CAP_*`, masked by the parent at spawn (no escalation); IPC handles with rights; no per-path/per-device rights, no prompts | K | SVC | WAIT: B4 | E |
| SEC04 | Code signing, Gatekeeper, notarisation | **partial**: release manifests are Ed25519-signed with key rotation and revocation; programs are checked by SHA-256 at update time only; `exec` verifies nothing | D | SVC | WAIT: B3, B4 | E |
| SEC05 | Secure boot, measured boot, SIP, sealed system volume | **missing**: loader checks a configured slot hash only; the ESP is trusted; no read-only system volume | K | SVC | WAIT: B12, B13 | E |
| SEC06 | Keychain and hardware-backed keys (Secure Enclave, TPM) | **missing**: none; Tether and update keys are plain files in /ETC | D | SVC+library | WAIT: B4, B13 | E |
| SEC07 | Disk encryption (FileVault) | **missing**: none; no AES in the tree (only ChaCha20-Poly1305) | KS | SVC | WAIT: B12, B13 | E |
| SEC08 | Firewall and network policy | **missing**: none; every socket owner with CAP_NET may connect or listen anywhere | KS | SVC | WAIT: B14, B4 | E |
| SEC09 | Privacy dashboard and permission UI | **missing**: design statement only ('local only, no background telemetry') | A | GUI | WAIT: B4, B9 | E |
| SEC10 | Crypto primitives library | **partial**: SHA-256/384/512, HMAC, HKDF, ChaCha20-Poly1305, X25519, Ed25519, ECDSA P-256/P-384 verify, RSA verify, bignum; checked against RFC vectors and Python `cryptography`. No AES, no signing for ECDSA/RSA, no password hashing | L | library | NOW | E |
| SEC11 | Certificate trust store management | **partial**: `/ETC/TRUST.BIN` built by `tools/make-trust.py`; X.509 chain validation, no revocation, no UI, no per-user roots | L | library+CLI | NOW | E |
| SEC12 | Audit log (who did what) | **missing**: required by docs/AGENT_CONTROL.md; nothing exists | D | SVC | WAIT: B4, B9 | E |
| SEC13 | Configuration profiles, MDM, Screen Time | **missing**: none | D | SVC+GUI | WAIT: B4, B16 | O |

### 8. Accessibility

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| ACC01 | Screen reader (VoiceOver) | **missing**: none | A | GUI+SVC | WAIT: B9, B7, B1 | E |
| ACC02 | Accessibility tree and API (AX) | **missing**: toolkit widgets carry no roles or labels | L | library+SVC | WAIT: B9 | E |
| ACC03 | Zoom / magnifier | **missing**: none; software compositor could scale | KS | SVC | NOW | E |
| ACC04 | Display accommodations (high contrast, reduce motion/transparency, colour filters) | **missing**: demanded by CALDERA_DESIGN_SYSTEM.md 'at the compositor level'; no settings store | KS | SVC | NOW | E |
| ACC05 | Keyboard access (full keyboard access, sticky/slow/mouse keys) | **partial**: toolkit has Tab/Shift-Tab and Enter/Space; `input_core.c` has no accessibility filters | KS | SVC | NOW | E |
| ACC06 | Speech (text-to-speech, dictation, voice control) | **missing**: none | D | SVC+GUI | WAIT: B7, B16 | O |
| ACC07 | Large text, dynamic type, cursor size | **missing**: fixed 5x7 bitmap font with integer scale only | L | library | WAIT: B1 | E |
| ACC08 | On-screen keyboard | **missing**: none | A | GUI | NOW+k: non-focus-stealing input window role | R |
| ACC09 | Switch control, braille and assistive hardware | **missing**: no USB classes beyond HID | D | SVC | WAIT: B13, B9 | O |

### 9. Networking and sharing

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| NET01 | IPv4 stack (ARP, ICMP, UDP, DHCP, DNS, TCP) | **exists**: `kernel/net.c` + virtio-net + `netsvc`; verified vs real host servers. Limits: no fragments, no congestion control, 8 sockets, 16 TCP slots, one waiting accept, no loopback path found | KS | SVC | NOW | E |
| NET02 | IPv6 (SLAAC, ND, ICMPv6, UDP, TCP) | **partial**: `kernel/net6.c`, `ping6`, `host -6`, `nc` over v6; no AAAA/RDNSS, DHCPv6, DAD, extension headers; `fetch`/`update` take IPv4 URLs only | KS | SVC | NOW | E |
| NET03 | TLS/HTTPS client | **partial**: `kernel/tls.c`, TLS 1.3 ChaCha20-Poly1305 only, X25519, ECDSA/RSA-PSS, X.509 chain + host name; no AES-GCM, resumption, revocation or server role | L | library | NOW | E |
| NET04 | HTTP client (curl) | **exists**: `fetch`: GET, chunked, redirects, `-o`, https; no POST, cookies, compression, keep-alive | A | CLI | NOW | E |
| NET05 | Web server | **exists**: `httpd`: static files, listings, traversal refusal; verified with host curl. One connection at a time | A | CLI+SVC | NOW | O |
| NET06 | Remote login (ssh; Tether) | **partial**: `tether`/`tetherd`: handshake, exec channel, interactive pty shell verified against an independent Python peer; no file copy, multiplexing, rekeying, host names | A | CLI+SVC | NOW | E |
| NET07 | Network settings (interfaces, static IP, DNS, proxy, locations) | **missing**: DHCP only; no config store; no syscall to set an address | A | GUI+CLI | NOW+k: net config syscalls | E |
| NET08 | mDNS / DNS-SD (Bonjour) | **missing**: IPv6 multicast MACs are handled for ND; no IPv4 multicast join, no responder | D | SVC | NOW+k: multicast group join | E |
| NET09 | Wi-Fi | **missing**: needs vendor firmware, 802.11 MAC and WPA2/3 supplicant | KS | SVC | WAIT: B13 | E |
| NET10 | Bluetooth | **missing**: none | KS | SVC | WAIT: B13 | E |
| NET11 | Real NIC drivers (Ethernet) | **missing**: virtio-net only | KS | SVC | WAIT: B13 | E |
| NET12 | VPN client | **missing**: none; no tunnel device or raw sockets (the client would be a daemon over a kernel tun device) | D | SVC+CLI | WAIT: B14 | O |
| NET13 | File sharing (SMB, NFS, WebDAV) | **missing**: none; one mounted volume only | D | SVC | WAIT: B12, B4 | O |
| NET14 | Screen sharing and remote desktop (VNC/RFB) | **missing**: none | D | SVC | NOW+k: CAP_SCREEN capture, input injection cap | O |
| NET15 | Network utilities (traceroute, netstat, ifconfig, dig) | **partial**: `ping`, `ping6`, `host`, `nc`, `fetch` exist; no way to read interface or socket tables | A | CLI | NOW+k: netinfo/sockinfo syscalls | E |
| NET16 | Socket API completeness (non-blocking, backlog, options, local sockets) | **partial**: TCP/UDP/UDPv6 sockets + `poll`; no non-blocking mode, backlog, options, raw, AF_UNIX-style local sockets | KS | SVC | NOW+k | E |
| NET17 | Web browser (Safari; Field) | **missing**: none; needs HTML/CSS/JS engine plus most of the platform | A | GUI | WAIT: B5, B1, B2, B10, B8, B14 | R |

### 10. Cloud and sync

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| CLD01 | Optional account and sign-in service | **missing**: none; Caldera's stated principle is local-only with no background telemetry | D | SVC+GUI | WAIT: B4, B16 | O |
| CLD02 | File sync (iCloud Drive class) | **missing**: none; needs change notification and placeholders | D | SVC | WAIT: B9, B12, B16 | O |
| CLD03 | Continuity and nearby sharing (Handoff, AirDrop, universal clipboard) | **missing**: none; needs Bluetooth/Wi-Fi and accounts | D | SVC | WAIT: B13, B4, B16 | O |

### 11. Backup and restore

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| BAK01 | Snapshot backup (Time Machine) | **missing**: none; needs an external disk (USB mass storage) and snapshots or a content-addressed store | D | SVC+GUI | WAIT: B12 | R |
| BAK02 | System update rollback (A/B kernel, journal) | **partial**: kernel A/B slots with trial boots verified in QEMU; user files journalled in `/UPDATE/OLD` (one generation); loader replace is not atomic | D | CLI+SVC | NOW | E |
| BAK03 | Migration/import assistant | **missing**: only the importer design in docs/APP_BUNDLE.md (separate secrets, produce a report) | A | GUI+CLI | NOW | R |
| BAK04 | Disk images and mounting (.dmg) | **missing**: one mounted volume, no mount table | KS | SVC | WAIT: B12 | E |

### 12. Printing and scanning

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| PRT01 | Print service (CUPS/IPP client, spooler) | **missing**: plan in docs/ARCHITECTURE.md (IPP, PWG-raster); HTTP and TLS clients exist; no mDNS | D | SVC | NOW+k: multicast for discovery | R |
| PRT02 | Print dialog and Printers settings | **missing**: none | A | GUI | NOW | R |
| PRT03 | Scanner (eSCL, Image Capture) | **missing**: none; needs HTTP+XML and image codecs (MED01) | A | GUI | NOW | O |
| PRT04 | PDF generation and print-to-PDF | **missing**: none | L | library | WAIT: B1, B15 | R |
| PRT05 | USB printing (IPP-over-USB) | **missing**: xHCI HID only; would be a user-space service over USB class access | D | SVC | WAIT: B13 | O |

### 13. Fonts, input methods, localisation

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| INP01 | Font rasteriser (outlines, anti-aliasing) | **missing**: fixed 5x7 ASCII bitmap font (95 glyphs, 6 px advance, `kernel/gfx/font5x7.h`), scaled by integers; a fixed-point rasteriser is possible before FP exists | L | library | NOW | E |
| INP02 | Text layout and shaping (bidi, Unicode DB, fallback) | **missing**: none; text is ASCII, bytes outside 32..126 draw as '?' | L | library | WAIT: B1 | E |
| INP03 | Bundled font set (display, UI, mono) | **missing**: design system requires a wide geometric display face and humanist UI face; assets not created | L | assets | NOW | E |
| INP04 | Keyboard layouts and switching | **partial**: US layout, shift/caps, key repeat 400/50 ms (fixed) in `input_core.c`; no other layouts, dead keys, compose | KS | SVC | NOW | E |
| INP05 | Input method framework (CJK, predictive, emoji) | **missing**: none | D | SVC+library | WAIT: B1, B9 | E |
| INP06 | Character and emoji picker, colour glyphs | **missing**: none | A | GUI | WAIT: B1 | R |
| INP07 | Localisation framework (string tables, plurals, formats, RTL) | **missing**: none; time zone data (TZif) exists | L | library | WAIT: B1, B3 | E |
| INP08 | Spell check, autocorrect, text substitution | **missing**: none | D | SVC+library | WAIT: B1, B9 | R |
| INP09 | Pointer and gesture settings (acceleration, multi-touch) | **missing**: absolute and relative pointers work; no acceleration, gestures or multi-touch | KS | SVC | NOW | E |

### 14. System services and daemons

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| SVC01 | Service manager / launcher (launchd) | **partial**: `user/init.c` (~1000 lines) is mostly a test harness that also runs `update`, `tz`, `sh`; no supervision, restart policy or service definitions | D | SVC | NOW+k: handle passing for service endpoints | E |
| SVC02 | Logging service (unified log) | **missing**: UART text via `DEBUG_PRINT`; no timestamps, levels, rotation | D | SVC | NOW | E |
| SVC03 | Settings store (defaults/plist) | **missing**: ad hoc files: `/ETC/UPDATE.CFG`, `/ETC/TZ`, `/ETC/TIME`, `/ETC/TRUST.BIN` | D | SVC+library | NOW | E |
| SVC04 | System Settings app (Climate) | **missing**: static sample window | A | GUI | NOW | E |
| SVC05 | Software update service | **partial**: client works (HTTP/HTTPS, signed manifests, A/B kernel and loader staging, key rotation); no daemon, schedule, UI, delta, bundle updates | D | SVC+CLI | NOW | E |
| SVC06 | Time service (timed) | **partial**: kernel clock with slewing, leaps, TZif zones; `ntp` one-shot with optional authentication; no periodic daemon, no NTS | D | SVC | NOW | E |
| SVC07 | Resolver and DNS cache | **partial**: A-record lookup inside programs (`netutil.h`); no cache, search domains, hosts file, AAAA | D | SVC+library | NOW | E |
| SVC08 | Search and indexing (Spotlight, mds) | **missing**: none; a filename index is easy, content index needs change events and Unicode | D | SVC+GUI | NOW+k: file change events | R |
| SVC09 | Quick Look and thumbnails | **missing**: none | D | SVC | WAIT: B9, MED01 | R |
| SVC10 | File types, default apps, URL handlers (Launch Services) | **missing**: no bundle metadata | D | SVC | WAIT: B3 | E |
| SVC11 | Disk and mount manager | **missing**: single FAT volume; no hot-plug, no mass storage | D | SVC | WAIT: B12, B13 | E |
| SVC12 | Hotplug device manager (IOKit/udev) | **missing**: USB enumerated once at boot, root ports only | D | SVC | WAIT: B13, B9 | E |
| SVC13 | User-space driver framework (DriverKit) | **missing**: ARCHITECTURE.md plans it; no MMIO/DMA/IRQ-to-user capabilities | KS | SVC | WAIT: B9, B13 | E |
| SVC14 | Crash reporter and diagnostics | **missing**: fault info captured per process (ESR/FAR/ELR) and printed; no report files, no backtraces | D | SVC+GUI | NOW+k: fault info and registers to a reporter | E |
| SVC15 | Scheduled jobs (cron, launchd timers) | **missing**: none | D | SVC+CLI | NOW | R |
| SVC16 | Power management service (sleep, wake, battery, thermal) | **missing**: none; no PSCI suspend, ACPI AML or battery drivers | D | SVC+GUI | WAIT: B13 | E |

### 15. Kernel and platform foundations (detail in section 3)

| ID | Item (macOS analogue) | Caldera today | Layer | Interface | Build | Dist |
|---|---|---|---|---|---|---|
| KRN01 | Virtual memory: larger address space, anonymous mmap, demand paging, shared memory, swap | **partial**: one 2 MiB user window (`CALDERA_USER_BASE` 0x400000..0x600000, 8 KiB stack); only mapping is a window picture at 0x1000000 + slot*2 MiB; identity-mapped kernel, no swap | K | kernel API | NOW | E |
| KRN02 | Floating point and SIMD for user programs | **missing**: traps at EL0; no FP state save in context switch | K | kernel API | NOW | E |
| KRN03 | Threads, futex, thread-local storage | **missing**: none; 8-process table, kernel tasks only | K | kernel API | NOW | E |
| KRN04 | Signals and job control | **missing**: `KILL` of own children and pty Ctrl-C only | K | kernel API | NOW | E |
| KRN05 | IPC v2 (named endpoints, handle passing, shared buffers, wait on many) | **partial**: kernel-wired capability channels (8 handles/process, 16-byte messages), pipes, `poll` (re-checks every 1 ms), window event queue; no handle transfer or service lookup | K | kernel API | NOW | E |
| KRN06 | Process model extras (env, larger args, process info, rename, ftruncate, mtime) | **partial**: spawn/wait/argv (16 args, 1 KiB) exist; no env, no rename, no truncate, no timestamps, no process info | K | kernel API | NOW | E |
| KRN07 | Scheduler (priorities, SMP, real time) | **partial**: preemptive round-robin, 12 kernel tasks, single CPU, IRQ-masking locks | K | kernel API | NOW | E |
| KRN08 | Native filesystem (journaled/COW, permissions, xattrs, symlinks, snapshots) | **missing**: FAT32 read/write only (LFN, no journal, ASCII creation) | KS | kernel API | NOW | E |
| KRN09 | VFS (mount table, device nodes, change notification, symlinks) | **partial**: per-process descriptor tables over a shared object pool; one volume, 64 objects, 8 pipes, 2 ptys, path max 128 | KS | kernel API | NOW | E |
| KRN10 | Storage drivers (NVMe, AHCI, SD, USB mass storage) | **missing**: virtio-blk (MMIO and PCI) only | KS | kernel API | WAIT: B13 | E |
| KRN11 | USB beyond HID (hubs, hotplug, interrupts, SuperSpeed, classes) | **partial**: xHCI root ports, HID keyboard/mouse/tablet verified in QEMU, polled | KS | kernel API | WAIT: B13 | E |
| KRN12 | GPU and display (virtio-gpu, modesetting, vsync, 3D) | **missing**: UEFI GOP framebuffer, software drawing, no vsync | KS | kernel API | WAIT: B8 | E |
| KRN13 | Power, ACPI, thermal | **missing**: `acpi.c` only reads MCFG for PCI ECAM | K | kernel API | WAIT: B13 | E |
| KRN14 | Platform: GICv3, DT/ACPI discovery, MSI, SMMU, SMP | **partial**: GICv2, fixed virt layout, FDT/ACPI parsers for ECAM only, no MSI, one CPU | K | kernel API | WAIT: B13 | E |
| KRN15 | Hardware crypto and entropy (ARM crypto extensions, TRNG) | **partial**: virtio-rng seeded ChaCha generator; no CPU crypto instructions (`-mgeneral-regs-only`) | K | kernel API | WAIT: B13 | E |
| KRN16 | Kernel debug and trace interface | **missing**: serial prints and host QEMU only | K | kernel API | NOW | E |


### 1.1 Where Ubuntu and Windows differ from macOS

These are the components the other two ship that the macOS list above does not already cover or names differently. They map onto existing rows; none adds a new kind of gap.

| Capability | macOS | Ubuntu | Windows | Caldera rows |
|---|---|---|---|---|
| Package manager and app store | App Store (Homebrew is third party) | apt, Snap, Software | winget, Microsoft Store | DEV08, section 5.4 |
| Service control | launchctl | systemd | Services | SVC01 |
| Task monitor | Activity Monitor | System Monitor | Task Manager | SYS07 |
| System log | Console, unified log | journald, Logs | Event Viewer | SVC02, SYS09 |
| Settings database | defaults, plist | dconf, gsettings | Registry | SVC03 |
| Driver management | system extensions | Additional Drivers, udev | Device Manager, driver store | SVC12, SVC13 |
| Disk encryption | FileVault | LUKS | BitLocker | SEC07 |
| Mandatory security layer | SIP, sandbox | AppArmor, Secure Boot shim | Defender, SmartScreen, Secure Boot | SEC03 to SEC05 |
| Firewall | Application Firewall | ufw | Defender Firewall | SEC08 |
| Enterprise management | MDM profiles | Landscape, SSSD | Group Policy, Active Directory | SEC13 |
| Terminal and shell | Terminal, zsh | gnome-terminal, bash | Windows Terminal, PowerShell | SYS01, SYS02 |
| Remote access | Screen Sharing, ssh | Remmina, ssh, RDP | Remote Desktop, OpenSSH | NET06, NET14 |
| Screen reader | VoiceOver | Orca | Narrator | ACC01 |
| Browser, mail, office | Safari, Mail, iWork | Firefox, Thunderbird, LibreOffice | Edge, Mail, Office | NET17, COM01, PRD02 to PRD04 |
| Printing | CUPS | CUPS | Print Spooler | PRT01 |
| Virtualisation and compatibility layers | Virtualization framework | KVM, containers | Hyper-V, WSL | not planned; needs KRN14 and a hypervisor |

---

## 2. Classification

### 2.1 Layer rules

* **Kernel**: only what must run privileged or enforce isolation: scheduling, address spaces, interrupts, capability enforcement, the boot path, the minimum drivers needed to boot (block, console, framebuffer).
* **Kernel-service**: drivers, filesystems and protocol stacks that sit behind the syscall boundary. Today the network stack, FAT/VFS, tty/pty, the compositor and window server (`kernel/gfx/`) and the input drivers are here. Section 3.3 says which should leave.
* **Daemon**: a user-space process with no window of its own that other programs talk to over IPC. None exists today: `init`, `httpd` and `tetherd` are the only long-running user programs, and none is discoverable by other programs.
* **Library**: code linked into programs. Caldera already has a good pattern: protocol logic written as *sans-I/O cores* (`kernel/tls.c`, `tether.c`, `http.c`, `sntp.c`, `update_manifest.c`, `x509.c`, the crypto directory) that are host-tested and linked unchanged into user programs (`tools/build-user.sh` compiles them with `-I kernel`). The directory name `kernel/` is misleading for these; moving them to `lib/` is free and removes the question "does this run in the kernel?" (roadmap phase 0).
* **Application**: has its own window or terminal and a user-visible purpose.

### 2.2 What "NOW" really means: the ceiling a program lives under today

A `NOW` app is buildable in C against the ABI as it stands, in the repo's own method (pure model code host-tested, thin GUI shell tested by injected input in QEMU). It will run, but inside these limits, taken from `kernel/abi.h`, `kernel/vfs.h`, `kernel/gfx/winsrv.h`, `user/gui.h` and `tools/build-user.sh`:

| Resource | Limit today | Consequence for apps |
|---|---|---|
| Address space | one 2 MiB window at 0x400000: image, bss, guard page, 8 KiB stack; frames over 5000 bytes are build errors | no `malloc`; all buffers static; editor files and decoded images must fit in about 1.5 MiB |
| Floating point | traps at EL0 (`CPACR_EL1.FPEN=01`, `process_kernel.c`); built `-mgeneral-regs-only` | no `double`, no libm, no JPEG with float IDCT, no TrueType with float, no Lua/JS as shipped; fixed point and integers only |
| Processes and tasks | 8 user processes (`CALDERA_PROCESS_TABLE`), 12 kernel tasks | init, a shell, a terminal, files and editor already approach the limit; services will not fit |
| Windows | **updated 2026-12-01 (P1b):** 16 system-wide, 8 per process, 16x16 to 2048x1536, 0xRRGGBB, picture mapped at 0x1000000 + slot x 16 MiB; roles bar, dock, popup, dialog; scroll, focus and close-request events | UTF-8 text-input events and a window-resize-by-program API remain; large windows need contiguous RAM |
| Window events | `MOVE DOWN UP KEY RESIZE` only | no scroll wheel, focus-in/out, close request, text-input (UTF-8) or drag events |
| Files | FAT32 only, one volume, path at most 128 bytes, 16 fds, `stat` returns size and is-dir, no rename, no timestamps, no permissions, no symlinks | a file manager cannot rename or show dates; `mv` is copy then remove |
| Text | ASCII 32..126, 5x7 glyphs in a 5x9 cell, 6 px advance at scale 1, integer scaling, no Unicode, no kerning | non-Latin text is impossible; UI is uppercase by convention |
| IPC | kernel-wired channels (8 handles per process, 16-byte messages), 8 pipes of 4 KiB, 8 sockets, 2 ptys; `poll` re-checks every 1 ms | no services, no clipboard, no notifications |
| Spawn | `spawn(path, argv, caps)`: 16 args, 1 KiB, stdio inheritance only, no environment, caps masked by the parent | no per-app environment, working directory or descriptor maps |
| Execution format | static `ET_EXEC` ELF, up to 8 segments, no dynamic linking, no signing check | no shared libraries or frameworks; every app statically links the toolkit |
| Audio, clipboard, camera, notifications | none | all related apps wait |

The toolkit (`user/gui.c`) is the right abstraction boundary: apps written against it will pick up better fonts, bigger windows and a user-space compositor without source changes if those layers keep the same calls. That is the main argument for building the minimum desktop now instead of waiting.

### 2.3 Blockers (WAIT reasons)

| Code | Blocker (what must exist first) | WAIT rows gated |
|---|---|---|
| B1 | Text stack beyond Latin bitmap: shaping, bidi, Unicode data, font fallback (rasterising outline fonts is NOW) | 19 |
| B2 | Process memory and libc: more than 2 MiB, malloc/mmap, FP/NEON, fuller libc, big static images | 11 |
| B3 | Bundle/package format, signing of apps, install/uninstall, per-app data, file-type registry | 5 |
| B4 | Identity and permissions: users, ownership, per-resource capabilities, entitlements, consent broker | 16 |
| B5 | Web engine (HTML/CSS/JS), which also needs B1, B2, B8, B10, B14 | 3 |
| B6 | Media codec stack: audio/video codecs, containers, A/V sync (image codecs are NOW) | 5 |
| B7 | Audio I/O: driver plus mixer service | 6 |
| B8 | GPU and display: virtio-gpu, vsync, modesetting, 3D, hardware decode, multi-display | 8 |
| B9 | User-space IPC and services: named endpoints, handle passing, shared buffers, wait-on-many, change events | 17 |
| B10 | Threads, futex, TLS, signals, job control | 4 |
| B11 | SDK and language runtime: Swift (or another high-level language) target, runtime, Foundation subset, UI framework | 3 |
| B12 | Native filesystem and storage: rename, xattrs, permissions, journaling/COW, snapshots, mounts, mass storage | 10 |
| B13 | Real-hardware platform: Wi-Fi, Bluetooth, NVMe/AHCI, USB classes, cameras, ACPI/DT, GICv3, SMP, power | 21 |
| B14 | Network services: AES-GCM TLS, mDNS, multicast, DHCPv6/AAAA, non-blocking sockets, raw/tun, firewall hooks | 5 |
| B15 | Document and content engines: PDF, office formats, rich text, HTML rendering for mail | 7 |
| B16 | External services and product decisions: accounts, sync servers, protocols (CalDAV, IMAP), licences | 10 |

B13 gates the most rows but can only be worked on real hardware (or QEMU device models), so it is last in the roadmap. Among the software blockers, B1, B9 and B4 gate the most rows. B2 is the technical prerequisite of the large tables in B1 and of B5, B11 and B15; B9 is the prerequisite of B7 and of most shell, security and service rows; B4 underlies the whole privacy model.

### 2.4 Distribution classes and the update system

**Rules used for the split.**

* **BUNDLED-ESSENTIAL (E)**: needed to boot, log in, recover, update, reach the network or administer the machine; or provides an ABI that other components depend on (toolkit runtime, libc, service manager, settings store, compositor); or is a security control (signature checks, firewall, keychain). Updated only as part of a *system release* (kernel, loader, essential components, ABI generation) so they cannot drift out of step. Cannot be uninstalled.
* **BUNDLED-REMOVABLE (R)**: first-party, ships on the image, self-contained, nothing else depends on it, and the system has a fallback when absent (a default-app registry, or the feature simply disappears). Updated independently of the kernel when it declares a compatible ABI range. Uninstall deletes the bundle and, on request, its data container.
* **OPTIONAL-INSTALLABLE (O)**: not in the base image. Reasons: large (office, Photos), unresolved licence or redistribution terms (git is GPL, which `docs/IDENTITY.md` allows only as a separate optional package; the Codex, Claude and OpenCode apps in `docs/APP_BUNDLE.md`; patent-encumbered codecs), niche or hardware-specific (VPN, assistive hardware, printers), service-bound (Messages, cloud) or developer tools. Installed and removed through Caldera Update.

Counts: 105 essential, 33 removable, 31 optional (of 169).

**What the update system has to grow to support the split.** `docs/UPDATES.md` today describes a *flat* release: one signed manifest listing every file with size and SHA-256, applied with a one-generation journal (`/UPDATE/OLD`), plus kernel and loader slots. That is exactly right for ESSENTIAL components and wrong for the other two classes:

| Concern | Today | Needed |
|---|---|---|
| Granularity | one manifest, every file | `component NAME serial` groups inside the signed manifest (or one manifest per component); a state file listing installed components so `update apply` never resurrects a removed app |
| Signing | one trust set `/ETC/UPDATE.KEY` (trusted and revoked Ed25519 keys, rotation via `trust`/`revoke` lines) | keep it for the system; add a developer trust set with a *capability ceiling per key* (a third-party key may sign `gui net` but never `boot time debug disk.raw`), same revoke-forever rule |
| Execution check | `exec` loads any ELF; hashes are checked only at update time | the service manager (not the kernel) verifies bundle signature and hash before spawn and computes the child's caps; kernel stays small. A later `exec`-time verification hook is possible |
| Rollback | kernel A/B slots with trial boots; user files get one generation in `/UPDATE/OLD`; loader replace is not atomic | essential set rolls back together with the kernel slot (a system release is one unit); bundles keep the previous version directory and swap with an atomic `rename` (needs `rename`, KRN06); longer term a read-only system volume (SEC05) with A/B |
| ABI coupling | `kernel/abi.h` is unversioned | `CALDERA_ABI_VERSION` and a bundle `abi N` line; the loader of bundles refuses a newer ABI; syscalls are append-only within a generation |
| Size | kernel image capped at 512 KiB for in-guest staging (`esp.c`: `len > 0x80000`); a local, git-ignored `build/arm64/kernel.elf` in the clone is about 413 KiB with symbols (may not match HEAD) | moving the compositor and network stack out of the kernel (section 3.3) is also what keeps the kernel inside its slot; the cap or slot size will otherwise have to grow |
| Transport | HTTP or HTTPS from GitHub Releases, flat layout | unchanged; apps can be served from the same release or from a developer's server because the manifest, not the transport, is trusted |

---

## 3. Kernel versus user space

### 3.1 What belongs in the kernel (the missing parts)

Everything below is blocked at the kernel boundary: a user-space program cannot add it. Rows are buildable in C against the current kernel unless the last column says hardware.

| ID | Gap | Why it must be in the kernel | Evidence of current state | Size | Verification (repo-style) |
|---|---|---|---|---|---|
| KRN01 | Larger user address space, anonymous `mmap`/`brk`, shared memory objects, demand paging, file mapping, later swap | page tables and isolation | one L3 table, a 2 MiB window (`CALDERA_USER_BASE`..`CALDERA_USER_TOP` in `abi.h`); only mapping is a window picture at a fixed slot VA | XL | extend `pagetable_test.c` and `process_test.c`; QEMU: allocate 64 MiB, guard pages, OOM kills exactly one process (`evil.c` variants), W^X mutation (map RW+X) must fail a test |
| KRN02 | FP/SIMD for user programs | trap handling and context-switch state | `CPACR_EL1.FPEN=01` in `process_kernel.c`; no FP save in the switch | S to M | two processes with different FP state interleaved under preemption; results compared with host IEEE doubles; mutation: skip the save |
| KRN03 | Threads, futex, thread-local storage (`TPIDR_EL0`) | scheduler, wait queues | a process has one kernel task | L | canary stress tests, futex wake-order tests (the `lock_stress.c` pattern) |
| KRN04 | Signals (SIGINT, SIGTERM, SIGCHLD, SIGSEGV delivery) and job control | delivery on return to EL0 | `KILL` of own children (E_AGAIN inside file calls), pty Ctrl-C hook | M to L | signal torture test; handler-frame corruption cases |
| KRN05 | IPC v2: handle transfer, named endpoints (registry held by the service manager), shared buffers, one wait over channels, fds and windows (replace the 1 ms `poll` re-check) | capability enforcement must live where handles live | channels wired at spawn; 8 handles; 16-byte `caldera_message {type, value, request}` | L | extend `ipc_test.c`/`process_test.c`; forged-handle fuzzing; QEMU ping-pong latency and throughput numbers recorded |
| KRN06 | Process extras: `spawn` with fd map, environment, cwd and process group (do not add `fork`); `rename`, `ftruncate`, timestamps, `procinfo`/`meminfo`/`sysinfo`, window roles and events | syscall surface | none of these exist | M | VFS and FAT model tests cross-checked with mtools (the repo's FAT method); QEMU scripts |
| KRN07 | Scheduler: priorities, sleeping mutex, SMP, real-time class | all CPU state | round-robin, one CPU, IRQ-masking locks | XL | `lock_stress.c` pattern on SMP; needs KRN14 |
| KRN08 | Native filesystem: journaled or copy-on-write, permissions, xattrs, symlinks, atomic rename, snapshots, Unicode names | on-disk integrity | FAT32 only | XL | host-side model plus power-cut injection (replay a prefix of block writes) and an independent `fsck`; image tool on the host as oracle |
| KRN09 | VFS: mount table, device nodes, change notification, symlinks, larger limits | namespace and notification | one volume, 64 objects, path 128 | M to L | `vfs_test.c` extension |
| KRN10 | Storage drivers: NVMe, AHCI, SD, USB mass storage | DMA and interrupts | virtio-blk only | L each | QEMU `-device nvme`, `usb-storage`; real hardware later |
| KRN11 | USB beyond HID: hubs, hot-plug, interrupts, SuperSpeed, classes | controller driver | xHCI root ports and HID, polled, `docs/INPUT.md` | L | QEMU `usb-hub`, `usb-storage`; `tools/test-usb.sh` pattern |
| KRN12 | GPU and display: virtio-gpu 2D then 3D, modesetting, vsync | device and scanout | UEFI GOP framebuffer, software drawing | L to XL | QEMU `virtio-gpu`; screendump oracle (`tools/screenshot-arm64.sh`) |
| MED04 | Audio drivers (virtio-snd, HDA, USB audio) | DMA buffers and interrupts | no sound device of any kind | L | QEMU `virtio-snd` with `-audiodev wav` capture compared with a reference tone; user-space mixer is B9 work |
| KRN13 | ACPI AML, power states, thermal, battery | firmware interface | `acpi.c` reads MCFG only | L (hardware) | QEMU PSCI for shutdown; suspend and thermal only on hardware |
| KRN14 | GICv3, device-tree/ACPI discovery, MSI, SMMU, SMP bring-up | platform | GICv2, fixed `virt` layout, FDT/ACPI parsers for ECAM only | XL (hardware) | QEMU `-smp`, `-M virt,gic-version=3` |
| KRN15 | Hardware crypto and entropy (ARM crypto extensions, TRNG) | privileged feature access, depends on KRN02 | virtio-rng seeded ChaCha generator, no AES at all | M | NIST/RFC vectors against the existing software code as oracle |
| KRN16 | Kernel debug/trace interface for debuggers and crash reports | privileged observation | serial prints, host QEMU | M | trace a known program; crash report golden files |

Deliberately **not** proposed for the kernel: `fork` (spawn with explicit inheritance is simpler and safer for a capability system), a Linux-style `ioctl` zoo, a kernel-resident window toolkit, in-kernel TLS or HTTP, any codec, any font code, a package manager, Spotlight, or MCP (`docs/AGENT_CONTROL.md` already argues the last one).

### 3.2 Mechanics that are not yet kernel features but should be designed with them

* **Sandboxing and namespaces** (SEC03): Caldera does not need Linux-style namespaces. The model is capability handles (already present for IPC) plus a broker that hands out file and device handles. Needed in the kernel: per-process resource limits (memory, fds, windows, sockets) and a rule that a process can only receive new handles through IPC v2. This replaces `CALDERA_CAP_*` flags over time.
* **Security modules**: a mandatory-access layer is unnecessary if every resource is a handle and handles are only granted by the brokers; what remains is auditing (SEC12) and ownership checks once a native filesystem exists.
* **Non-blocking I/O and `epoll`**: one `wait(handles[], timeout)` primitive that accepts fds, channels, windows and timers is enough; Caldera should not copy `select`/`poll`/`epoll`/`kqueue` as four APIs.
* **File change events** are a kernel feature (KRN09); Spotlight, sync and Vault auto-refresh all need them.

### 3.3 What should move out of the kernel, and the migration path

| Component | Where it is now | Target | Prerequisite | Cost and risk | Order |
|---|---|---|---|---|---|
| Compositor, window server, window manager, desktop drawing | `kernel/gfx/compositor.c`, `winsrv.c`, `wm.c`, `desktop.c`, `wallpaper.c`, `kernel/arch/aarch64/compositor_task.c` (a kernel task) | user process `strata` (daemon plus shell UI) | KRN05 (surface sharing, events), a framebuffer-map capability, an input-event capability | needs a fast, copy-free surface path (the existing `WIN_MAP` is a seed: a kernel-owned page set mapped into a client); a compositor crash must not blank the screen (keep a tiny in-kernel panic/console renderer, as fbcon does) | first |
| Input drivers and routing | `virtio_input.c`, `xhci.c`, `usb_hid.c`, `input_core.c` | drivers stay in the kernel for now; `input_core` decode becomes a library; routing becomes an event channel to the session | KRN05 | low; events are tiny | with the compositor |
| Network stack | `kernel/net.c`, `net6.c`, `netsvc.c` (a 1 kHz pump task) | user process `netd` linking the same sans-I/O stack; kernel keeps the virtio-net driver and a packet ring | KRN05 plus shared buffers; socket fds backed by IPC (a "remote fd" kind in the VFS); `poll` integration | extra copies and context switches per packet (acceptable under QEMU, measure first); a `netd` crash loses TCP state (restart policy in SVC01); init and `update` need the network early, so `netd` starts first; firewall and per-app policy become natural (SEC08) | second |
| TLS, HTTP, SNTP, Tether, update manifest | already sans-I/O libraries linked into user programs | stay libraries; move directory to `lib/` | none | none | phase 0 |
| tty/pty line discipline | `kernel/tty.c`, `vfs.c` | stays in the kernel (small, latency-sensitive, tied to console) | n/a | n/a | no move |
| FAT driver and VFS | `fat.c`, `vfs.c` | stay until a native filesystem exists; then consider a filesystem server only if the native one is large | KRN08 | moving the boot filesystem to user space complicates boot and recovery | last, probably never |
| Clock and time zones | `clock_core.c`, `tz.c`, `CLOCK` syscall | kernel keeps the clock; zone rule evaluation could be a library | none | low value | optional |
| Update staging (`BOOTSLOT`, ESP writes) | kernel (`esp.c`) | stays; it needs raw ESP access and the CAP_BOOT right | n/a | tiny | no move |
| Device drivers generally | kernel | user-space drivers via a DriverKit-like framework (SVC13) once MMIO, DMA, and IRQ-to-user capabilities exist; RTL-SDR already planned this way in `docs/ARCHITECTURE.md` | KRN05, KRN14 (SMMU) | the largest effort in this table; benefits arrive only with many third-party drivers | much later |

**Migration recipe for the compositor** (each step ends with the existing tests green):
1. Window roles, scroll/focus/close events and a `launch` path in the *kernel* compositor (phase 1), so apps are written once.
2. Make the compositor core a library that draws into a caller-supplied surface (`caldera_comp_render` already takes a surface; `compositor_test.c` and `wm_test.c` already run it on the host).
3. Build `strata` as a user program with the same library, a framebuffer-map capability and an input-event channel, started by init instead of the kernel task; the window protocol stays the `WINDOW` syscall, now served over IPC by `strata`.
4. Remove the kernel task; keep the kernel's panic renderer.
5. Oracle: `tools/test-input.sh`, `tools/test-gui.sh`, `tools/test-usb.sh` and the screendump comparisons pass unchanged before and after.

**Migration recipe for the network stack** is the same shape: library first (already true), a packet ring plus `netd`, a remote-fd kind, then switch `fetch`, `update`, `tether`, `httpd` to it. Oracle: `tools/test-net.sh`, `test-https.sh`, `test-update*.sh`, `test-tether.sh`, `test-httpd.sh`, `test-ipv6.sh`, plus the host suite for the stack itself.

### 3.4 Microkernel opportunities, honestly

What Caldera already has that makes selective microkernel-style splits cheap: capability channels with rights, per-process address spaces, fault containment, sans-I/O protocol cores, and a habit of testing logic on the host. What it lacks: IPC that can carry handles and bulk data, wait-on-many, and any way for one process to find another.

| Option | What it means | Benefits | Costs |
|---|---|---|---|
| A. Stay monolithic | compositor, net, VFS, drivers in the kernel; apps in user space | least work; fastest path to a visible desktop | every driver and parser bug is a kernel bug; the `kernel/` tree is already about 15,400 lines of dense C (part of it sans-I/O libraries that also run in user space); kernel image nears its 512 KiB slot cap; no per-app network policy |
| B. Selective hybrid (recommended) | kernel keeps VM, scheduling, IRQs, IPC, capability enforcement, boot filesystem, minimal drivers; compositor and `netd` become services; later user-space drivers where devices are numerous | crash isolation where bugs are most likely (parsers, protocol state); policy hooks (firewall, input routing); smaller kernel; services are testable in isolation | IPC v2 must be fast and correct first (KRN05); two context switches per service call; restart and state-loss policy needed; boot ordering gets stricter; debugging crosses processes |
| C. Pure microkernel (seL4/L4/Fuchsia style) | everything including drivers and filesystems in user space | smallest TCB; strongest isolation story, matches the "local only" ethos | needs an IOMMU (SMMU) for DMA isolation (KRN14), IRQ forwarding, MMIO capabilities, a user-space driver framework; large performance and engineering cost; QEMU hides most DMA risks so progress would be hard to validate |

The recommendation is B because the two components most worth isolating (the compositor and the network stack) are already sans-I/O or library-shaped, and everything else in the kernel is small. The cost to keep honest: the first measurement after IPC v2 lands must be a published ping-pong latency and a compositor frame-time number; if IPC cannot carry a 60 Hz event stream and zero-copy surfaces comfortably, the move waits.

---

## 4. Roadmap

### 4.1 Phases (dependency-ordered)

Verification vocabulary follows the repo's method (`HANDOFF.md`): implement, host test with sanitizers, QEMU test, **mutation check** (break the code on purpose, a test must fail), and an **independent oracle** wherever one exists (Python `cryptography`, Pillow, zlib, mtools, OpenSSL, a Python peer, host `ffmpeg`, FreeType).

| Phase | Deliverables | Verification | Size | Depends on | Unblocks |
|---|---|---|---|---|---|
| P0 Ground truth | fix the stale docs (section 0); `CALDERA_ABI_VERSION`; move sans-I/O cores from `kernel/` to `lib/`; a host check that the syscall count in docs equals `abi.h` | host script; builds unchanged | S | none | SDK headers, honest planning |
| P1 Desktop-enabling ABI | raise limits (processes, windows, fds, window size to screen size); `rename`, timestamps, `procinfo`/`sysinfo`; window roles (bar, dock, popup, modal), scroll/focus/close/UTF-8 text events; pty window size and raw mode; `launch` from dock; `CAP_SCREEN` capture; `CAP_DISK` raw block access | host tests (`winsrv_test`, `vfs_test`, `fat_test` with mtools cross-check); QEMU injected input (`test-input.sh` pattern); mutation checks | M | P0 | P2, P3, SYS and SHL rows |
| P2 Minimum desktop apps and toolkit v2 | Terminal, Vault, editor (GUI and TUI), Climate, image viewer, calculator, activity monitor, screenshot, Software Update UI, Strata bar and dock; toolkit lists, scroll, multi-line text, menus, dialogs, tabs | each app = host-tested model + QEMU screendump and injected-input test; VT parser compared with Python `pyte` as oracle; file listings vs mtools; editor vs a Python reference buffer with random operations; ASan/UBSan fuzzing of models | L | P1; P3 for image viewer and screenshot | first honest "usable in QEMU" claim |
| P3 Core libraries | inflate/deflate, PNG, baseline JPEG (integer IDCT), small `libc` growth (static-arena `malloc`, `snprintf`, `qsort`, `strtol`, time), icon renderer | vectors against Python zlib and Pillow; fuzzing with ASan; size budgets | M | none (parallel to P1/P2) | image viewer, screenshots, icons, assets, Quick Look |
| P4 Process-model foundation | KRN02 FP/NEON, KRN01 heap and large address space, environment, KRN03 threads/futex/TLS, KRN04 signals, spawn with fd map; port or complete a real libc (musl is MIT and the roadmap already names it) | extend `process_test.c` hostile cases; QEMU FP torture and OOM containment; musl's `libc-test` as independent oracle; mutation: skip FP save, skip guard page | XL | none for FP; P1 for syscalls | libm, Lua-class VMs, large files, ports, Swift, browsers |
| P5 IPC v2 and system services | KRN05; service manager (grow `init`), `logd`, settings store, crash reporter, scheduled jobs; clipboard and notification services as the first clients | host tests of handle tables and forged-handle fuzzing; QEMU crash/restart-a-service tests; recorded latency numbers | XL | P4 shared memory part; P1 | compositor and `netd` moves, clipboard, DnD, notifications, audio server, search |
| P6 Packaging, signing, entitlements | `.capp` bundle, component-aware release manifest, developer trust sets with capability ceilings, install/uninstall/update/rollback, Launch Services registry, manifest `caps` mapped to `CALDERA_CAP_*` | extend `manifest_test.c`/`trust_test.c` (fuzz, tamper, ceiling violation); QEMU install, tamper and rollback runs modeled on `test-update.sh`; mutation: ceiling not enforced | L | P5 (service manager), P1 (`rename`) | removable and optional apps, third-party apps, Swift packaging |
| P7 Identity and permissions | users and login, ownership and mode bits (or a permission overlay until P8), per-resource capabilities and the file-open broker (powerbox), consent prompts, audit log, keychain v1 | capability-escalation tests in the style of `evil.c`; QEMU negative tests per capability (as already done for NET); host fuzzing | XL | P5, P6; P8 for real file ownership | privacy UI, keychain, cloud accounts, multi-user |
| P8 Native filesystem and storage | journaled/COW filesystem with snapshots, xattrs, atomic rename; mount table, device nodes, change events; USB mass storage and NVMe | host model, power-cut injection, independent `fsck` and image tool; QEMU `nvme`/`usb-storage` | XL | P4 (memory), P1 | encryption, backup, Spotlight, real permissions, installer on a native volume |
| P9 Text stack | P9a outline-font rasteriser, bundled fonts, UTF-8 end to end, font abstraction in the toolkit (NOW after P4 for FP, or fixed-point before). P9b shaping, kerning, normalisation, line breaking, bidi, localisation, IME | P9a: glyph rasterisation vs FreeType on the host (pixel tolerance), toolkit golden screendumps. P9b: Unicode conformance files (BidiTest, LineBreakTest, NormalizationTest) as oracles | L, then XL | P3; P4 for comfort | documents, mail, accessibility sizing, browser |
| P10 User-space compositor and `netd` | per section 3.3 | existing QEMU test suite unchanged | L each | P5 | GPU work, firewall, per-app network policy, smaller kernel |
| P11 Audio, GPU, media | virtio-snd and audio server; virtio-gpu; codecs and containers; players | host decoders vs reference output (host `ffmpeg`), QEMU `-audiodev wav` capture compared with a reference waveform, screendump oracle | XL | P5, P4 | MED rows, calls, screen reader and speech |
| P12 SDK and language runtimes | C SDK package; Rust `no_std` pilot; Lua-class VM; Swift toolchain spike, then runtime, CalderaUI, `caldera swift build` | hello-app builds and runs in QEMU; Swift stdlib validation subset run in the guest; output compared with the host toolchain | XL | P4, P6, P9a, P5 | third-party ecosystem |
| P13 Network completeness and services | AES-GCM TLS suites, mDNS/DNS-SD, DHCPv6, AAAA, firewall, non-blocking sockets and backlog; IPP/eSCL print and scan; WebDAV; IMAP/SMTP; WireGuard-style VPN (the ChaCha20-Poly1305 and X25519 parts already exist) | RFC vectors; OpenSSL as TLS oracle; CUPS and the owner's real printer for IPP (as `docs/ARCHITECTURE.md` suggests); Python peers | L | P5, P10 | PRT, COM01, NET rows |
| P14 Installer, recovery, setup, backup | installer with GPT writer and FAT/native format; recovery image; Setup Assistant; Migration tool (design already in `docs/APP_BUNDLE.md`); snapshot backup | QEMU installs onto blank disks and boots; fault-injection during install; tamper tests | L | P1 (disk caps), P6; P8 for snapshots | a system that can be installed by someone other than its author |
| P15 Real hardware | hardware target decision; GICv3, ACPI/DT discovery, SMP, NVMe, USB hubs, power, Wi-Fi, Bluetooth, GPU drivers | only on hardware; adopt a "Verified on hardware" evidence label next to the existing labels in `docs/ARCHITECTURE.md` | XL | decision; P4, P5 | everything beyond QEMU |
| P16 Content apps and the browser | Mail, Calendar, Contacts, Notes, Reminders, Photos, Music, Video, PDF, office; browser engine port | per app: model tests plus injected-input QEMU tests; engine conformance suites | XL (many) | P4, P5, P6, P9, P11, P13 | a mainstream daily driver |

### 4.2 Ordering and parallel tracks

Two tracks can run concurrently because the toolkit is the stable seam between them.

* **Track A (visible)**: P0, P1, P2, P3 on today's process model. Result: a usable developer desktop in QEMU.
* **Track B (foundations)**: P4, P5, P6, then P10 and P9. Each lands without changing app source if the ABI is append-only.
* **Then**: P7 and P8 (together they make the privacy and storage story real), P11 to P14, with P15 starting once the hardware decision is made. P16 is last and is where the roadmap's multi-year cost sits (the browser engine in particular).

What unblocks what, in one line each: FP and heap (P4) unlock libm, Lua, JS, Swift and large documents; IPC v2 (P5) unlocks every daemon; bundles (P6) unlock the three distribution classes; text stack (P9) unlocks every non-ASCII user; native filesystem (P8) unlocks real permissions, snapshots and backup.

### 4.3 The smallest set of apps for genuine daily work

"Daily work" here means a developer or power user working inside Caldera on text, files, a terminal and the network. A mainstream user also needs a browser, mail, calendar and documents (P16).

| App | Already available | New work it depends on | Size | Notes |
|---|---|---|---|---|
| Strata bar, dock and launcher (session shell) | static drawings, window manager core, clock | window roles, `launch`, notification stub, window list | M | replaces the in-kernel preview content; foundation for every other row |
| Terminal | `openpty`, `poll`, `sh -i`, Ctrl-C via the master side, window MAP | VT100/xterm parser, scrollback in a static buffer, pty window size and raw mode, key to escape-sequence mapping, clipboard (interim kernel one) | M | verify the parser against Python `pyte`; 80 columns fit at 6 px per cell in 640 px |
| Vault (file manager) | `readdir`/`stat`/`open`, `cp` logic, `rm` | `rename`, timestamps, icons, a trash directory, spawn-on-open with an extension map, list and scroll widgets | M to L | thumbnails and Quick Look wait for P3/P5 |
| Editor (GUI plus TUI) | window MAP, toolkit text box | multi-line text widget, gap buffer, undo, find; TUI first (S) because it also works over Tether | M | file size bounded by the 2 MiB window until P4 |
| Climate (settings) | CLOCK/zone calls, `/ETC` config files, `update` CLI | settings store (SVC03), panes for date/time, update, appearance flags (need compositor support), network (read-only until NET07), privacy statement | M | the 'privacy: local only' statement is part of the design system |
| Image viewer | window MAP | PNG/JPEG (P3), bigger windows (P1) | S after P3 | |
| Calculator | toolkit | none (integers) or FP (P4) | S | good first toolkit-v2 test |
| Activity Monitor | `kill` | `procinfo`/`meminfo`, list widget | S | |
| Screenshot | none in the guest | `CAP_SCREEN`, PNG writer | S | also the base for remote desktop |
| Software Update UI | `update` CLI | spawn plus pipes, notification, Climate pane | S | |
| Installer and recovery | A/B slots, `update rollback`, GPT builder on the host | `CAP_DISK`, GPT writer in C, FAT format | L | a separate image; essential for anyone but the author |

Smallest slice that is demonstrable: Strata + Terminal + Vault + editor, because those four make Caldera self-hosting for text work inside the VM.

### 4.4 Verification principles for the roadmap

1. Every new component is split into a **pure model** (host-tested, fuzzed, sanitizers) and a thin shell (QEMU-tested by injected input and screendumps).
2. Choose an **independent oracle** before writing code: another implementation, a standard test-vector set, or a host tool (`pyte`, zlib, Pillow, mtools, FreeType, OpenSSL, Unicode conformance files).
3. Run a **mutation check** for each new test; it is already the repo's habit and it caught real gaps.
4. Keep the existing QEMU scripts as regression oracles when moving subsystems (section 3.3).
5. Label evidence with the architecture contract's labels; add "Verified on hardware" once it applies.

---

## 5. Languages, SDK and the app model

### 5.1 Decision

| Option | Runs on Caldera today | What it needs | Best use | Risks | Verdict |
|---|---|---|---|---|---|
| C (clang, freestanding, static `ET_EXEC`) | yes: every program in `user/` | nothing new | kernel, drivers, toolkit, first-party apps, services | memory unsafety in every service | ship first |
| Rust `no_std` + `alloc` (target `aarch64-unknown-none-softfloat` matches today's no-FP userland) | not in the tree; untested here | a second toolchain in the zsh build; a global allocator over a static arena until KRN01; `libcaldera` C bindings | daemons that parse hostile input (`netd`, `logd`, IPP/IMAP clients, update) | build complexity; `std` needs a full platform port later; `docs/ARCHITECTURE.md` already allows "Rust or C" for services | pilot one daemon after P5 |
| Swift, Embedded Swift subset | no | a pinned toolchain targeting `aarch64-none-elf`, an allocator, a runtime shim; no Foundation; SWIFT_SUPPORT.md itself calls Embedded Swift experimental | CalderaUI experiments, tiny apps | experimental status; FP availability must be checked with the pinned toolchain | spike only after P4 |
| Swift, full stdlib + Foundation + Concurrency | no | see 5.2 | the third-party app language | very large port surface, platform patches to the compiler and stdlib | gate on P4, P6, P9a, P5 |
| Small scripting VM (Lua-class) | no | `malloc`, `setjmp`, `strtod`, FP (P4) | automation, configuration, extension points, agent glue | none notable | after P4 |
| WebAssembly guests with a small interpreter | no | guest memory beyond 2 MiB (P4), WASI-style imports mapped to capabilities | sandboxed third-party apps in any language, including Swift via its Wasm target | interpreter speed; GUI API design | evaluate in P6/P12 as the alternative to a native SDK |
| C++ | no | libc++ subset or `-fno-exceptions -fno-rtti`, threads | ports (browser engine, codecs) | runtime size | after P4 |

**Realistic first shipment**: C apps on `libcaldera` + the toolkit, with the shell as the scripting layer; a Rust pilot daemon; a Lua-class VM once FP and heap exist. Everything that needs an ecosystem language waits for the SDK.

### 5.2 What Caldera needs to host Swift

| Requirement | Today | Needed |
|---|---|---|
| Compiler target and stdlib platform support | none; docs describe a stale `x86_64-unknown-none` target | a custom triple or `aarch64-none-elf` for Embedded Swift; platform conditionals in stdlib and runtime for a new OS in the full variant |
| libc surface the runtime links against | `libc.c`: str*/mem*/printf/atoi, no `malloc` | `memcpy` family, `malloc`/`free`/`posix_memalign`, `abort`/`exit`, atomics, `strtod`/`snprintf` for number formatting, `time`, `qsort` as needed |
| Heap and address space | 2 MiB window, no heap | KRN01: a stdlib plus runtime is larger than the whole current window; even hello world needs more than 2 MiB unless Embedded |
| Floating point | disabled for EL0 | KRN02, mandatory: `Double` appears in string conversion, `Date`, and Foundation |
| Threads and TLS | none | KRN03: thread-local runtime state; pthread subset for Concurrency and Foundation; `libdispatch` additionally needs a wait/wake and event primitive (KRN05) |
| Linking | static only, no `dlopen` | static linking of the stdlib is acceptable at first; dynamic linking (DEV03) is needed to share ~tens of MB of frameworks between apps |
| Foundation subset | none | start with the pure-Swift Foundation essentials (`Data`, `Date`, `URL`, JSON, basic formatting); defer ICU-backed internationalisation (large data files) until P9; avoid porting all of swift-corelibs-foundation first |
| File and process APIs | no `rename`, mtime, env | KRN06 |
| Unicode `String` | stdlib has its own tables, but rendering needs fonts | P9 for any non-ASCII display |
| UI framework | `user/gui.c` only | CalderaUI over the compositor protocol (already the plan in SWIFT_SUPPORT.md): an IPC protocol, not syscalls, so it is language-neutral |
| Packaging | none | `.capp` (section 5.4) |
| Stable ABI | `abi.h` is a Caldera-private contract, unversioned | a versioned C ABI header (`libcaldera`); Swift, Rust and C bindings generated from one schema |

How `docs/SWIFT_SUPPORT.md` frames it: user space only, C ABI imports, CalderaUI as Caldera's own framework (not SwiftUI), runtime/stdlib/GUI/JSON/HTTP/TLS/MCP/package manager/text shaping all outside the kernel. That framing is right and compatible with this plan; only its "current limitation" paragraph and its target triple are out of date (section 0). Verify the actual Embedded Swift and Wasm status against the toolchain pinned at spike time rather than from this document.

### 5.3 Recommended sequence

1. Now: define `libcaldera` as a header and static library of the 47 syscalls plus the toolkit, with a version number (P0/P1).
2. After P4: Lua-class VM and a Rust pilot daemon; toolchain spike for Embedded Swift as a hello-world app.
3. After P6: decide native SDK versus WASM guests for third parties using the same manifest and capability model.
4. After P9a/P5: CalderaUI and the full Swift runtime, only if the spike showed a viable path.

### 5.4 App model

**Bundle layout** (a directory today on FAT, a sealed archive for transport). Reconcile the two working names: `.cpk` is the signed transport archive (a manifest and files), `.capp` is the installed application bundle directory it expands into.

```
/APPS/NOTES.CAPP/
  MANIFEST.TXT          signed, same text grammar family as the update manifest
  BIN/NOTES.ELF         static ET_EXEC today; dynamic or PIE later
  RES/                  icons (several sizes plus high-contrast variants, per the design system), STRINGS.EN, accessibility metadata
  LIB/                  private libraries (after DEV03)
/DATA/APPS/com.caldera.notes/    per-app writable container, created at install, deleted on uninstall if asked
```

```
caldera-app 1
id com.caldera.notes
version 1.0.0
abi 1
min-os 0.3.0
exec /BIN/NOTES.ELF
caps gui
needs clipboard notify
file /BIN/NOTES.ELF 48200 <sha256>
signer <ed25519 public key>
sig <ed25519 signature over every byte above>
```

This reuses `kernel/update_manifest.c` (a strict freestanding parser that is already fuzzed), the Ed25519 verification, and the trust-set rules (`trust`/`revoke`, no lock-out). Bundle apps are verified by the service manager before spawn; the kernel only enforces the resulting capabilities.

**Entitlements mapped to the existing capability flags**

| Manifest entitlement | Maps to | Status | Notes |
|---|---|---|---|
| `gui` | `CALDERA_CAP_GUI` (32) | exists | almost every app |
| `net` | `CALDERA_CAP_NET` (4) | exists | refine to `net.client`, `net.server`, `net.local`; per-destination policy needs the firewall (SEC08) |
| `spawn` | `CALDERA_CAP_SPAWN` (2) | exists | shells, launchers; child caps are masked by the parent, which makes the service manager the trusted launcher |
| `time` | `CALDERA_CAP_TIME` (16) | exists | the time service only; never granted to apps |
| `boot` | `CALDERA_CAP_BOOT` (8) | exists | the update service only |
| `debug` | `CALDERA_CAP_DEBUG` (1) | exists | development images only |
| `fs.container` (default), `fs.user` (open-panel handles), `fs.any` | new | missing | the default is the app's own container; other files arrive as handles from a trusted open/save panel (powerbox pattern), not ambient paths |
| `clipboard`, `notify` | new | missing | brokered through services (P5) |
| `audio.out`, `audio.in`, `camera`, `screen.capture`, `input.inject` | new | missing | consent prompts; `input.inject` and `screen.capture` are what accessibility tools and the agent-control service need |
| `disk.raw`, `proc.all`, `net.config`, `install` | new | missing | installer, Activity Monitor, network settings, package service; essential-class only |

The kernel flag word has 26 spare bits, but flags are process-wide ambient authority. The direction in section 3.2 is to move toward capability handles and keep the flags as a compatibility summary.

**IPC**

| Need | Mechanism | Status |
|---|---|---|
| App to compositor | the existing `WINDOW` operations, later carried over IPC with a shared-buffer handle per window | exists (kernel-served) |
| App to service | a named endpoint requested from the service manager, which hands out a channel handle only if the manifest lists the need | missing (KRN05) |
| Messages | fixed header plus 16-byte control payload (the existing `{type, value, request}` with `request` as a correlation id), bulk data in a shared buffer | partial (header exists, no shared buffers) |
| Waiting | one `wait` over channels, fds, windows and timers | partial (`poll` over fds, 1 ms re-check) |
| Schemas | a small IDL that generates C, Rust and Swift bindings | missing |
| Automation and agents | `agentd` over the same endpoints with levels 0 to 4 from `docs/AGENT_CONTROL.md`, audited | missing |

---

## 6. Things macOS does that are easy to forget

| Feature | What it involves | Caldera gap | Layer | Phase |
|---|---|---|---|---|
| Spotlight-like indexing | filename and content index, importers per type, privacy exclusions, query UI | none; needs file change events and Unicode | D, A | P5/P8 (filename index earlier) |
| Quick Look and thumbnails | sandboxed per-type renderers invoked from Vault | none; needs image codecs and IPC | D | P5, P3 |
| Time Machine-like snapshots | snapshots, hourly history, restore UI, exclusion rules | none; needs native filesystem and a disk | D, A | P8, P14 |
| Gatekeeper, notarisation, XProtect | signature check at first launch, revocation list, malware definitions | signing exists only for updates | D | P6 |
| Keychain and Passwords | encrypted store, per-app access lists, biometric/hardware keys | none; keys in `/ETC` | D, L | P7 |
| Accessibility APIs | AX tree, assistive-app entitlement, system-wide shortcuts | none | L, D | P5 plus toolkit semantics |
| Input methods | CJK, predictive text, emoji, dictation hooks | none | D | P9b |
| Fonts | system fonts, fallback chains, Font Book, user fonts, colour glyphs | bitmap 5x7 only | L | P9 |
| Localisation | string tables, plural rules, locale formats, RTL layout, per-app language | none; TZif present | L | P9b |
| Power and thermal | sleep, wake, lid, battery estimates, thermal throttling, App Nap | none; QEMU hides it | K, D | P15 |
| Crash reporting and sysdiagnose | per-crash report with backtrace and registers, opt-in sharing | fault registers are captured and printed only | D | P5, KRN16 |
| Update UX | progress, restart prompts, deferral, release notes, rollback visible | CLI only | A, D | P2/P6 |
| Recovery mode and Safe Mode | separate recovery image, repair, reinstall, restore, reset | A/B slots are the only building block | A | P14 |
| Installer and Setup Assistant | language, region, network, account, privacy, appearance, migration | none | A | P14 |
| Migration Assistant | import settings and files with a secrets-aware report | design in `docs/APP_BUNDLE.md` only | A | P14 |
| Trash and Put Back | move to trash, restore location, auto-empty | `rm` is permanent | A, L | P2 (with `rename`) |
| Document autosave, versions, undo system | atomic save, version history, system undo manager | none | L | toolkit v2 / P8 |
| File types, tags and default apps (UTI, xattrs) | type registry, per-file metadata, Open With | none | D, L | P6, P8 |
| Services, Share sheet, Shortcuts, AppleScript | inter-app automation | `docs/AGENT_CONTROL.md` is the natural equivalent | D | P5, P7 |
| Drag and drop, rich pasteboard types, promised data | typed clipboard, cross-app drag | none | L, D | P5 |
| Memory pressure, compression, swap, app termination policy | jetsam-like policy, purgeable caches | no swap, no policy | K | P4 |
| Background items and login items | per-user launch registry with user-visible switches | none | D | P5/P6 |
| Disk space management | purgeable data, cache eviction, quotas | none | D | P8 |
| Focus modes and Do Not Disturb | notification filtering by context | no notifications at all | D | P5 |
| Night Shift, True Tone, colour profiles | display colour pipeline | none | KS | P11 (GPU) |
| Multi-touch and trackpad gestures | gesture recogniser, inertia, haptics | pointer only | KS, L | P15 |
| Firmware boot picker, startup disk, NVRAM | choose OS or slot at boot | loader reads `BOOT.CFG` only | K | P14/P15 |
| Secure erase and "reset to clean install" | cryptographic erase, factory reset flow (moodboard shows it) | none | A | P14 with P7 encryption |
| Legal notices and open-source acknowledgements | a place that lists licences of vendored code (the repo has a `NOTICE` file) | none; matters once permissive code is vendored | A | P6 |
| Diagnostics opt-in | explicit, off by default | the design statement is "no background telemetry" | A | policy decision |

---

## 7. Open decisions and risks

1. **Hardware target.** Every driver and power row (P15) depends on whether Caldera targets a generic ARM SystemReady board or PC, or only virtual machines. `docs/ARCHITECTURE.md` warns that Apple Silicon needs reverse-engineered drivers. Decide before KRN10 to KRN14 start.
2. **Font and asset licences.** The design system allows "licensed or original" fonts but "original or generated" assets with source records. Pick permissive-licence fonts early (P9a) and record sources.
3. **Package naming.** `.cpk` versus `.capp` (section 5.4 proposes both, different roles). Change `docs/IDENTITY.md` and `docs/SWIFT_SUPPORT.md` together.
4. **The agent apps (Codex, Claude, OpenCode).** Redistribution and porting terms are unresolved in `docs/APP_BUNDLE.md`; the plan here treats them as OPTIONAL-INSTALLABLE with first-run offers. A native client over the agent-control service may be the only option that does not need a browser-class runtime.
5. **FAT as the long-term user volume.** It has no permissions, timestamps granularity issues, ASCII-only creation and no journal. Native FS (P8) is a prerequisite for any permission model that is not an overlay.
6. **Browser strategy.** Porting an existing engine (WebKit, a Servo-class Rust engine, or a from-scratch independent engine) needs P4, P5, P9, P11, P13 and a C++ or Rust toolchain; licences must be reviewed at port time. This is the largest single item and the one that decides whether Caldera is a developer system or a general one.
7. **TLS 1.3 with one cipher suite.** Most servers accept ChaCha20-Poly1305, but AES-GCM is the mandatory suite in the TLS 1.3 specification; some servers will refuse. Add AES-GCM (also needed for disk encryption) before relying on HTTPS for mail or sync.
8. **Capability model migration.** Replacing the six ambient flags with handle-based rights touches every program that is spawned today; do it behind the manifest layer (P6/P7) so apps never see the change.
9. **Single-developer verification cost.** The repo's method (oracle, sanitizers, mutation check, QEMU) is its strength and also what makes each item slower than a port. Where a mature permissive implementation exists (inflate, JPEG, musl, FreeType-class rasteriser), vendoring plus the same test discipline is cheaper than rewriting, provided licences are recorded in `NOTICE`.
10. **Evidence limits of this analysis.** Statuses are from source and docs; sizes are relative; third-party facts about Swift, Rust targets and engine licences are stated from general knowledge and must be re-checked when the work starts.
