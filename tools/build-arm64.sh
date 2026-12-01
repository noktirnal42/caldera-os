#!/bin/zsh
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
LLVM_BIN="${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}"
CC="$LLVM_BIN/clang"
OUT="$ROOT_DIR/build/arm64"
mkdir -p "$OUT/esp/EFI/BOOT" "$OUT/esp/EFI/CALDERA"
"$CC" -target aarch64-none-elf -c kernel/arch/aarch64/entry.S -o "$OUT/entry.o"
zsh "$ROOT_DIR/tools/build-user.sh"
"$CC" -target aarch64-none-elf -c kernel/arch/aarch64/context.S -o "$OUT/context.o"
"$CC" -target aarch64-none-elf -c kernel/arch/aarch64/user_entry.S -o "$OUT/user_entry.o"
"$CC" -target aarch64-none-elf -c kernel/arch/aarch64/user_blobs.S -o "$OUT/user_blobs.o"
"$CC" -target aarch64-none-elf -c kernel/arch/aarch64/sched_test.S -o "$OUT/sched_test.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 ${CALDERA_TEST_EXCEPTION:+-DCALDERA_TEST_EXCEPTION} ${CALDERA_TEST_TIMER_IRQ:+-DCALDERA_TEST_TIMER_IRQ} ${CALDERA_BUILD_TAG:+-DCALDERA_BUILD_TAG=\"$CALDERA_BUILD_TAG\"} -c kernel/arch/aarch64/main.c -o "$OUT/main.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/exception.c -o "$OUT/exception.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/memory.c -o "$OUT/memory.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/pmm.c -o "$OUT/pmm.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/pagetable.c -o "$OUT/pagetable.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/mmu.c -o "$OUT/mmu.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/heap.c -o "$OUT/heap.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/framebuffer.c -o "$OUT/framebuffer.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/timer.c -o "$OUT/timer.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/irq.c -o "$OUT/irq.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/task.c -o "$OUT/task.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/sched_policy.c -o "$OUT/sched_policy.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/ipc.c -o "$OUT/ipc.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -DCALDERA_KERNEL ${CALDERA_UNSAFE_NO_LOCKS:+-DCALDERA_UNSAFE_NO_LOCKS} -c kernel/lock.c -o "$OUT/lock.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/lock_stress.c -o "$OUT/lock_stress.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/process.c -o "$OUT/process.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/elf.c -o "$OUT/elf.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/vfs.c -o "$OUT/vfs.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/tty.c -o "$OUT/tty.o"
for g in gfx desktop wallpaper wm compositor winsrv; do "$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/gfx/$g.c -o "$OUT/gfx_$g.o"; done
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -I kernel -c kernel/arch/aarch64/desktop_show.c -o "$OUT/desktop_show.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/netsvc.c -o "$OUT/netsvc.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/console_in.c -o "$OUT/console_in.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/path.c -o "$OUT/path.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/virtio.c -o "$OUT/virtio.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/virtio_blk.c -o "$OUT/virtio_blk.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/virtio_probe.c -o "$OUT/virtio_probe.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/virtio_bus.c -o "$OUT/virtio_bus.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/platform_kernel.c -o "$OUT/platform_kernel.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/smp.c -o "$OUT/smp.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/installer.c -o "$OUT/installer.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/install.c -o "$OUT/k_install.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/gptw.c -o "$OUT/k_gptw.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/fatfmt.c -o "$OUT/k_fatfmt.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/fs_test.c -o "$OUT/fs_test.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/fat.c -o "$OUT/fat.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/gpt.c -o "$OUT/gpt.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/blockdev.c -o "$OUT/blockdev.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/net.c -o "$OUT/net.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/net6.c -o "$OUT/net6.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/http.c -o "$OUT/http.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/virtio_net.c -o "$OUT/virtio_net.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/net_bringup.c -o "$OUT/net_bringup.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/libc_min.c -o "$OUT/libc_min.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/virtio_rng.c -o "$OUT/virtio_rng.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/virtio_input.c -o "$OUT/virtio_input.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/xhci.c -o "$OUT/xhci.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/usb_hid.c -o "$OUT/k_usb_hid.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/input_core.c -o "$OUT/k_input_core.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -I kernel -c kernel/arch/aarch64/compositor_task.c -o "$OUT/compositor_task.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/rng_kernel.c -o "$OUT/rng_kernel.o"
for m in clock; do "$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/$m.c -o "$OUT/$m.o"; done
for m in clock_core timeutil sntp leap tz; do "$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/$m.c -o "$OUT/k_$m.o"; done
for m in pci virtio_pci esp; do "$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/$m.c -o "$OUT/$m.o"; done
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/bootcfg.c -o "$OUT/k_bootcfg.o"
for m in random; do "$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/$m.c -o "$OUT/$m.o"; done
for m in sha256 chacha20poly1305; do "$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -I kernel -c kernel/crypto/$m.c -o "$OUT/k_$m.o"; done
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/process_kernel.c -o "$OUT/process_kernel.o"
"$CC" -target aarch64-none-elf -ffreestanding -fno-stack-protector -fno-builtin -mgeneral-regs-only -O2 -c kernel/arch/aarch64/user_test.c -o "$OUT/user_test.o"
ld.lld -m aarch64elf -nostdlib -T kernel/arch/aarch64/linker.ld "$OUT/entry.o" "$OUT/context.o" "$OUT/sched_test.o" "$OUT/main.o" "$OUT/exception.o" "$OUT/memory.o" "$OUT/pmm.o" "$OUT/pagetable.o" "$OUT/mmu.o" "$OUT/heap.o" "$OUT/framebuffer.o" "$OUT/timer.o" "$OUT/irq.o" "$OUT/task.o" "$OUT/sched_policy.o" "$OUT/ipc.o" "$OUT/lock.o" "$OUT/lock_stress.o" "$OUT/process.o" "$OUT/elf.o" "$OUT/vfs.o" "$OUT/tty.o" "$OUT/gfx_gfx.o" "$OUT/gfx_desktop.o" "$OUT/gfx_wallpaper.o" "$OUT/gfx_wm.o" "$OUT/gfx_compositor.o" "$OUT/gfx_winsrv.o" "$OUT/virtio_input.o" "$OUT/xhci.o" "$OUT/k_usb_hid.o" "$OUT/k_input_core.o" "$OUT/compositor_task.o" "$OUT/desktop_show.o" "$OUT/console_in.o" "$OUT/netsvc.o" "$OUT/path.o" "$OUT/virtio.o" "$OUT/virtio_blk.o" "$OUT/virtio_probe.o" "$OUT/virtio_bus.o" "$OUT/platform_kernel.o" "$OUT/smp.o" "$OUT/installer.o" "$OUT/k_install.o" "$OUT/k_gptw.o" "$OUT/k_fatfmt.o" "$OUT/fs_test.o" "$OUT/fat.o" "$OUT/gpt.o" "$OUT/blockdev.o" "$OUT/net.o" "$OUT/http.o" "$OUT/net6.o" "$OUT/virtio_net.o" "$OUT/net_bringup.o" "$OUT/libc_min.o" "$OUT/virtio_rng.o" "$OUT/pci.o" "$OUT/virtio_pci.o" "$OUT/esp.o" "$OUT/clock.o" "$OUT/k_clock_core.o" "$OUT/k_timeutil.o" "$OUT/k_sntp.o" "$OUT/k_leap.o" "$OUT/k_tz.o" "$OUT/k_bootcfg.o" "$OUT/rng_kernel.o" "$OUT/random.o" "$OUT/k_sha256.o" "$OUT/k_chacha20poly1305.o" "$OUT/process_kernel.o" "$OUT/user_test.o" "$OUT/user_entry.o" "$OUT/user_blobs.o" -o "$OUT/kernel.elf"
"$LLVM_BIN/llvm-objcopy" -O binary "$OUT/kernel.elf" "$OUT/esp/EFI/CALDERA/KERNEL.BIN"
"$CC" -target aarch64-pc-windows-msvc -DCALDERA_ARM64 -ffreestanding -fno-builtin -fno-stack-protector -fshort-wchar -O2 -c bootloader/main.c -o "$OUT/loader.o"
for m in kernel/bootcfg kernel/crypto/sha256 kernel/fdt kernel/acpi; do "$CC" -target aarch64-pc-windows-msvc -DCALDERA_ARM64 -ffreestanding -fno-builtin -fno-stack-protector -fshort-wchar -O2 -c $m.c -o "$OUT/loader_${m:t}.o"; done
lld-link /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:arm64 /out:"$OUT/esp/EFI/BOOT/BOOTAA64.EFI" "$OUT/loader.o" "$OUT/loader_bootcfg.o" "$OUT/loader_sha256.o" "$OUT/loader_fdt.o" "$OUT/loader_acpi.o"
"$LLVM_BIN/llvm-readobj" --file-headers "$OUT/esp/EFI/BOOT/BOOTAA64.EFI" | head -20

# Keep the test disk's /BIN in step with the freshly built user programs (host-only, needs mtools and the disk image).
FS_DISK="$OUT/virtio-fs.img"
if [[ -f "$FS_DISK" ]] && command -v mcopy >/dev/null; then
  OFFSET=1048576
  mmd -i "$FS_DISK@@$OFFSET" ::/BIN 2>/dev/null || true
  mmd -i "$FS_DISK@@$OFFSET" ::/ETC 2>/dev/null || true
  mcopy -i "$FS_DISK@@$OFFSET" -o user/etc/test.sh ::/ETC/TEST.SH
  ZTMP="$(mktemp -d "${TMPDIR:-/tmp}/caldera-zones.XXXXXX")"; mkdir -p "$ZTMP/zoneinfo"
  python3 -I tools/make-zoneinfo.py "$ZTMP/zoneinfo" > /dev/null && mcopy -i "$FS_DISK@@$OFFSET" -s -m -o "$ZTMP/zoneinfo" ::/ETC/
  print "UTC" > "$ZTMP/tz"; mcopy -i "$FS_DISK@@$OFFSET" -D s "$ZTMP/tz" ::/ETC/TZ 2>/dev/null || true
  rm -rf "$ZTMP"
  for prog in init hello evil spin echo cat ls wc mkdir rm cp grep head pwd tail sort uniq touch mv tee find tr cut seq basename dirname sed sleep uptime diff nc host fetch httpd update random tether tetherd date ntp tz gdemo gbar term files edit settings calc mon shot view ping6 ps sysinfo pkg install setup launch sh; do mcopy -i "$FS_DISK@@$OFFSET" -o "$OUT/user/$prog.elf" "::/BIN/${(U)prog}.ELF"; done
fi
