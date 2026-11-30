# M1 Boot Proof

**Status: verified in QEMU on 2026-11-29.**

## What is proven

- `BOOTX64.EFI` is a valid x86_64 PE/COFF UEFI application.
- UEFI firmware finds the fallback boot path at `EFI/BOOT/BOOTX64.EFI`.
- The loader locates the EFI filesystem and reads `EFI/CALDERA/KERNEL.BIN`.
- The loader obtains GOP framebuffer metadata.
- The loader calls `ExitBootServices` and transfers control to the kernel.
- The freestanding kernel enters at `0x100000`, initializes COM1 serial output, and renders the Caldera boot mark into the GOP framebuffer.
- The kernel loads its own GDT and IDT, enumerates the UEFI memory map, and exercises an early physical-page arena.
- A legacy PIC/PIT IRQ0 timer reaches the installed IDT gate and produces ten kernel ticks.

## Reproduction

From the project root:

```sh
tools/build.sh
CALDERA_DISPLAY=none tools/run-qemu.sh
```

Observed serial trace:

```text
Caldera loader: starting Strata...
CALDERA: kernel entered
CALDERA: GOP pixel format = 0x00000001
CALDERA: GDT and IDT loaded
CALDERA: conventional memory base = 0x0000000000808000
CALDERA: page allocator first page = 0x0000000000808000
CALDERA: page allocator write test = 0x000000CA
CALDERA: PIT timer and IRQ0 enabled
CALDERA: framebuffer proof rendered
CALDERA: timer tick proof = 0x000000000000000A
```

For the visual check:

```sh
CALDERA_DISPLAY=cocoa tools/run-qemu.sh
```

The QEMU window showed an obsidian field, an ember Caldera ring, a magma core, and the `CALDERA` wordmark. This is a procedural bring-up mark, not the final production logo asset.

## Recorded artifacts

```text
62d26698b71c7d9862720f02d1534653ab74e4cff60b6d016347f42cb569f047  build/BOOTX64.EFI
11583934213eae76fe3c2ad32f892bc8d0daebd83db0444f517ca6a41d1bfc79  build/kernel.elf
c3fe4043dd5bd62a69d1ab5725f0c8c5cd2b0c74ce6a054b950be448d90b025a  build/esp/EFI/CALDERA/KERNEL.BIN
```

## Limitations

- This is a loader/kernel proof, not a usable operating system.
- No full virtual-memory manager, scheduler, storage driver, compositor, input system, native service manager, or desktop shell exists yet.
- The QEMU run used the bundled x86_64 EDK2 firmware and QEMU's FAT directory backend, not a finalized installer disk image.
- VirtualBox remains unverified because `VBoxManage` is not installed on the host.
