#!/bin/zsh
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
OUT="$ROOT_DIR/build/arm64"
ESP_DIR="${CALDERA_ESP:-$OUT/esp}"
FIRMWARE="${QEMU_SHARE:-/opt/homebrew/opt/qemu/share/qemu}"
[[ -n "${CALDERA_ESP_IMAGE:-}" ]] || test -f "$ESP_DIR/EFI/BOOT/BOOTAA64.EFI"
VIRTIO_ARGS=()
if [[ -f "$OUT/virtio-rw.img" && -f "$OUT/virtio-ro.img" ]]; then
  # Modern (v2) virtio-mmio transports; snapshot=on keeps the host images pristine, writes go to a temporary file.
  VIRTIO_ARGS=(-global virtio-mmio.force-legacy=false
    -drive if=none,id=vrw,format=raw,file="$OUT/virtio-rw.img",snapshot=on -device virtio-blk-device,drive=vrw
    -drive if=none,id=vro,format=raw,file="$OUT/virtio-ro.img",readonly=on -device virtio-blk-device,drive=vro)
  # A partitioned FAT32 disk for the filesystem test. CALDERA_FS_IMAGE overrides the file and CALDERA_FS_PERSIST=1 keeps the
  # guest's writes (otherwise snapshot=on discards them) so the result can be inspected on the host with mtools.
  FS_IMAGE="${CALDERA_FS_IMAGE:-$OUT/virtio-fs.img}"
  FS_SNAPSHOT=on
  [[ -n "${CALDERA_FS_PERSIST:-}" ]] && FS_SNAPSHOT=off
  if [[ -f "$FS_IMAGE" ]]; then
    VIRTIO_ARGS+=(-drive if=none,id=vfs,format=raw,file="$FS_IMAGE",snapshot=$FS_SNAPSHOT
                  -device virtio-blk-device,drive=vfs)
  fi
fi
# CALDERA_STANDALONE=1: no test disks and no separate system disk: the machine has only the boot disk (CALDERA_ESP_IMAGE), as after an installation (tools/test-install-boot.sh)
[[ -n "${CALDERA_STANDALONE:-}" ]] && VIRTIO_ARGS=()
# A virtio network device on QEMU's user-mode network (guest 10.0.2.15, gateway and host 10.0.2.2, DNS 10.0.2.3).
# CALDERA_HOSTFWD=HOSTPORT forwards 127.0.0.1:HOSTPORT on the host to port 8080 of the guest (for the web-server test).
NETDEV=user,id=vnet0
[[ -n "${CALDERA_HOSTFWD:-}" ]] && NETDEV="user,id=vnet0,hostfwd=tcp:127.0.0.1:${CALDERA_HOSTFWD}-:8080"
NET_ARGS=(-global virtio-mmio.force-legacy=false -netdev "$NETDEV" -device virtio-net-device,netdev=vnet0)
# The host random source for the kernel's generator. CALDERA_NO_RNG=1 omits it (used to test the "not seeded" path: getrandom must refuse).
[[ -z "${CALDERA_NO_RNG:-}" ]] && NET_ARGS+=(-object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-device,rng=rng0)
# Input devices for the live desktop: a keyboard and an absolute pointer (tablet) by default; CALDERA_MOUSE=1 adds a relative mouse, CALDERA_NO_INPUT=1 omits all of them.
# (QEMU hands button events to the most recently registered pointer device that has buttons. With a tablet and a mouse both present, the tablet must be registered last so that it gets the buttons together with
# its absolute moves; on the virtio-mmio machine QEMU's registration order happens to give that, on PCI it must be asked for explicitly.)
if [[ -z "${CALDERA_NO_INPUT:-}" ]]; then
  if [[ -n "${CALDERA_MOUSE:-}" ]]; then NET_ARGS+=(-device virtio-keyboard-device -device virtio-mouse-device -device virtio-tablet-device)
  else NET_ARGS+=(-device virtio-keyboard-device -device virtio-tablet-device); fi
fi
# CALDERA_USB=1 adds an xHCI controller with a USB keyboard and tablet (and CALDERA_USB=mouse also a USB mouse): the same events arrive through the USB HID driver.
if [[ "${CALDERA_USB:-}" == bare ]]; then NET_ARGS+=(-device qemu-xhci,id=xhci)           # a controller only: devices are plugged in later through QMP device_add
elif [[ -n "${CALDERA_USB:-}" ]]; then NET_ARGS+=(-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 -device usb-tablet,bus=xhci.0); [[ "$CALDERA_USB" == mouse ]] && NET_ARGS+=(-device usb-mouse,bus=xhci.0); fi
# CALDERA_USB_HUB=1 (with CALDERA_NO_INPUT) puts a USB hub on the controller with a keyboard, a tablet and a mouse BEHIND it.
if [[ -n "${CALDERA_USB_HUB:-}" ]]; then NET_ARGS+=(-device qemu-xhci,id=xhci -device usb-hub,bus=xhci.0,port=1 -device usb-kbd,bus=xhci.0,port=1.1 -device usb-tablet,bus=xhci.0,port=1.2 -device usb-mouse,bus=xhci.0,port=1.3); fi
# CALDERA_USB_STORAGE=/path/to/raw.img attaches that image as a USB mass storage device on the xHCI controller (implies CALDERA_USB).
if [[ -n "${CALDERA_USB_STORAGE:-}" ]]; then [[ -z "${CALDERA_USB:-}" ]] && NET_ARGS+=(-device qemu-xhci,id=xhci); NET_ARGS+=(-drive if=none,id=usbd,format=raw,file="$CALDERA_USB_STORAGE" -device usb-storage,drive=usbd,bus=xhci.0); fi
# CALDERA_PCI_ONLY=1 turns every virtio device (the test disks, the system disk, network, random source, keyboard, tablet, mouse) from a virtio-mmio slot into a modern virtio PCI function, so the machine
# has no virtio-mmio devices at all: the situation on VirtualBox and real hardware, where devices are discovered on the PCI bus (see kernel/arch/aarch64/virtio_bus.c).
if [[ -n "${CALDERA_PCI_ONLY:-}" ]]; then
  for ((i = 1; i <= ${#VIRTIO_ARGS[@]}; i++)); do VIRTIO_ARGS[i]="${VIRTIO_ARGS[i]/virtio-blk-device/virtio-blk-pci,disable-legacy=on}"; done
  for ((i = 1; i <= ${#NET_ARGS[@]}; i++)); do
    NET_ARGS[i]="${NET_ARGS[i]/virtio-net-device/virtio-net-pci,disable-legacy=on}"; NET_ARGS[i]="${NET_ARGS[i]/virtio-rng-device/virtio-rng-pci,disable-legacy=on}"
    NET_ARGS[i]="${NET_ARGS[i]/virtio-keyboard-device/virtio-keyboard-pci,disable-legacy=on}"; NET_ARGS[i]="${NET_ARGS[i]/virtio-tablet-device/virtio-tablet-pci,disable-legacy=on}"; NET_ARGS[i]="${NET_ARGS[i]/virtio-mouse-device/virtio-mouse-pci,disable-legacy=on}"
  done
fi
# CALDERA_INSTALL_TARGET=/path/to/disk.img attaches a blank disk (its first sector holds the marker CALDERA-INSTALL-TARGET, see tools/test-install.sh) that the kernel installs the running system onto
[[ -n "${CALDERA_INSTALL_TARGET:-}" ]] && VIRTIO_ARGS+=(-drive if=none,id=vinst,format=raw,file="$CALDERA_INSTALL_TARGET" -device virtio-blk-device,drive=vinst)
# CALDERA_QMP=/path/to/socket exposes the QMP control socket (tools/qemu_input.py injects keyboard and pointer events through it)
QMP_ARGS=()
[[ -n "${CALDERA_QMP:-}" ]] && QMP_ARGS=(-qmp "unix:$CALDERA_QMP,server,nowait")
# CALDERA_MONITOR=/path/to/socket exposes the QEMU monitor (used by tools/screenshot-arm64.sh)
MONITOR_ARGS=(-monitor none)
[[ -n "${CALDERA_MONITOR:-}" ]] && MONITOR_ARGS=(-monitor "unix:$CALDERA_MONITOR,server,nowait")
# CALDERA_ESP_IMAGE=/path/to/raw-fat.img boots a real writable disk image instead of the emulated directory (used by tools/test-ab.sh: the loader writes BOOT.CFG)
ESP_DRIVE=(format=raw,file=fat:rw:"$ESP_DIR",if=none,id=esp)
[[ -n "${CALDERA_ESP_IMAGE:-}" ]] && ESP_DRIVE=(format=raw,file="$CALDERA_ESP_IMAGE",if=none,id=esp)
# Watchdog for a QEMU/EDK2 wedge (found while root-causing rare test failures): once in a few hundred boots the firmware sits in a busy loop polling the guest timer during device connection and never
# reaches the loader (the guest CPU spins at 100% in cntvct_el0 reads for as long as you let it; QEMU's own main loop stays responsive; 6 s is the normal time to the loader). If the loader has not
# started after CALDERA_FW_WATCHDOG seconds (default 45; 0 turns this off), kill that QEMU and start it again, at most three times, saying so on the console.
# CALDERA_SMP=N gives the machine N processors (the kernel starts the others and parks them: tools/test-smp.sh)
SMP_ARGS=(); [[ -n "${CALDERA_SMP:-}" ]] && SMP_ARGS=(-smp "$CALDERA_SMP")
QEMU_CMD=(qemu-system-aarch64 "${VIRTIO_ARGS[@]}" "${NET_ARGS[@]}" -machine virt,gic-version=${CALDERA_GIC:-2}${CALDERA_NO_ACPI:+,acpi=off}${CALDERA_NO_HIGHMEM:+,highmem=off} -cpu cortex-a72 "${SMP_ARGS[@]}" -m 512M
  -drive if=pflash,format=raw,readonly=on,file="$FIRMWARE/edk2-aarch64-code.fd"
  -drive "${ESP_DRIVE[@]}"
  -device virtio-blk-pci,drive=esp,disable-legacy=on -device ramfb
  -serial stdio "${MONITOR_ARGS[@]}" "${QMP_ARGS[@]}" -display "${CALDERA_DISPLAY:-none}")
WATCHDOG="${CALDERA_FW_WATCHDOG:-45}"
if [[ "$WATCHDOG" == 0 ]]; then exec "${QEMU_CMD[@]}"; fi
for attempt in 1 2 3; do
  WD_LOG="$(mktemp "${TMPDIR:-/tmp}/caldera-wd.XXXXXX")"
  "${QEMU_CMD[@]}" > >(tee "$WD_LOG") &
  QP=$!
  started=0
  for i in $(seq 1 $((WATCHDOG * 2))); do
    if grep -aq "Caldera loader: starting" "$WD_LOG" 2>/dev/null; then started=1; break; fi
    kill -0 $QP 2>/dev/null || { started=1; break; }                  # QEMU ended by itself: nothing to watch
    sleep 0.5
  done
  if (( started )); then rm -f "$WD_LOG"; rc=0; wait $QP || rc=$?; exit $rc; fi
  print "run-qemu: firmware stalled (no loader after ${WATCHDOG} s, attempt $attempt of 3): restarting QEMU"
  kill -9 $QP 2>/dev/null || true; wait $QP 2>/dev/null || true; rm -f "$WD_LOG"; sleep 1
done
print "run-qemu: the firmware stalled three times in a row"; exit 1
