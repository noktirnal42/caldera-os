#!/bin/zsh
# A machine with no virtio-mmio devices at all (CALDERA_PCI_ONLY=1: the test disks, system disk, network card, random source, keyboard and tablet are all virtio PCI functions), like VirtualBox or real hardware.
# The kernel must find every device through the PCI bus (kernel/arch/aarch64/virtio_bus.c) and the same tests must pass as on the MMIO machine: filesystem, programs from disk, DHCP and IPv6 networking, the random
# source, and the desktop with its input devices. Other suites (input, gui, net, ...) can be run on this machine too: `CALDERA_PCI_ONLY=1 zsh tools/test-qemu-all.sh gui net`.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-pci.XXXXXX")"; LOG="$WORK/boot.log"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$ROOT_DIR/build/pci.log" 2>/dev/null; rm -rf "$WORK"' EXIT
rc=0
( CALDERA_PCI_ONLY=1 CALDERA_FS_IMAGE=build/arm64/virtio-fs.img zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 120); do grep -aq "compositor: running at" "$LOG" && break; sleep 2; done
sleep 3
T="$(tr -d '\r' < "$LOG")"
chk() { if print -r -- "$T" | grep -aq -- "$1"; then print -- "ok:   $2"; else print -- "FAIL: $2 (no '$1' in the log)"; rc=1; fi }
nochk() { if print -r -- "$T" | grep -aq -- "$1"; then print -- "FAIL: $2"; rc=1; else print -- "ok:   $2"; fi }
nochk "virtio-mmio slot" "the machine really has no virtio-mmio devices (none was found)"
print -- "      virtio PCI functions found: $(print -r -- "$T" | grep -ac 'virtio-pci device')  ($(print -r -- "$T" | grep -a 'virtio-pci device' | sed 's/.*: //' | sort | uniq -c | tr -s ' ' | tr '\n' ',' ))"
chk "virtio-pci device .*: net device" "the network card was found on the PCI bus"
chk "virtio-pci device .*: rng device" "the random-number device was found on the PCI bus"
chk "virtio-pci device .*: input device" "the input devices were found on the PCI bus"
chk "FAT32 filesystem test passed" "the system disk (virtio-blk over PCI) mounts and passes the filesystem and program-loading tests"
chk "init: processes, pipes, files, directories and the utilities all ok" "user programs ran from that disk (init and every utility check passed)"
chk "network test passed" "DHCP, ARP, ICMP, DNS, UDP, TCP and HTTP work over the PCI network card"
chk "ipv6 slaac=0x0000000000000001" "IPv6 autoconfiguration works over it"
chk "random source ready: virtio-rng hardware seed" "the kernel's random source is seeded from the PCI device"
chk "init: random ok (hardware-seeded)" "getrandom works"
chk "compositor: running at 800x600, input devices: 2" "the desktop starts with its keyboard and tablet found over PCI"
chk "message-signalled interrupt check passed" "PCI block I/O completes through MSI-X interrupts delivered by the GICv2m frame (the legacy line is not used)"
nochk "FAILED" "no failure lines in the log"
[[ $rc == 0 ]] && print -- "virtio-over-PCI machine test passed" || print -- "virtio-over-PCI machine test FAILED"
exit $rc
