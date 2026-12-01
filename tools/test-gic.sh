#!/bin/zsh
# The interrupt controller, serial port and timer are found from the firmware's own tables instead of QEMU virt's addresses being compiled in (kernel/acpi.c, kernel/fdt.c, bootloader/main.c, kernel/arch/aarch64/platform_kernel.c).
# Four machines, each booted to the desktop: GICv2 and GICv3, each described by ACPI (the default) and by the device tree alone (QEMU's acpi=off). The defaults the kernel falls back on are GICv2's, so a GICv3 machine
# can only work if the kernel really uses what the loader read from the firmware: the preemptive scheduler (timer PPI), the virtio interrupts (SPIs) and the UART all need the right controller.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-gic.XXXXXX")"; mkdir -p build/gic
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
rc=0
run() { # label gic noacpi
  local log="$WORK/$1.log"
  local envs=(CALDERA_GIC=$2 CALDERA_FS_IMAGE=build/arm64/virtio-fs.img); [[ -n "$3" ]] && envs+=(CALDERA_NO_ACPI=1)
  ( env $envs zsh tools/run-qemu-arm64.sh > "$log" 2>&1 & )
  for i in $(seq 1 120); do grep -aq "compositor: desktop session: system disk mounted" "$log" && break; sleep 2; done
  sleep 3; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2; cp "$log" "build/gic/$1.log"
  T="$(tr -d '\r' < "$log")"
}
chk() { if print -r -- "$T" | grep -aq -- "$1"; then print -- "ok:   $2"; else print -- "FAIL: $2 (no '$1' in the log)"; rc=1; fi }
nochk() { if print -r -- "$T" | grep -aq -- "$1"; then print -- "FAIL: $2"; rc=1; else print -- "ok:   $2"; fi }
for spec in "v2-acpi 2 '' ACPI GICv2" "v3-acpi 3 '' ACPI GICv3" "v2-dt 2 1 'device tree' GICv2" "v3-dt 3 1 'device tree' GICv3"; do
  eval "set -- $spec"; label=$1; gic=$2; noacpi=$3; src=$4; name=$5
  print -- "-- $name described by $src"
  run "$label" "$gic" "$noacpi"
  chk "platform: $name distributor 0x0000000008000000" "the kernel took the $name controller from the firmware"
  if [[ $gic == 3 ]]; then chk "redistributors 0x00000000080A0000" "the redistributor range was read from the tables"; else chk "cpu interface 0x0000000008010000" "the CPU interface was read from the tables"; fi
  chk "PL011 0x0000000009000000 (interrupt 0x0000000000000021)" "the serial port and its interrupt came from the tables"
  chk "timer interrupt 0x000000000000001E, from the firmware's tables \[$src\]" "the timer interrupt came from the $src (INTID 30)"
  chk "preemptive scheduler test passed" "timer interrupts drive preemption through the $name"
  chk "interrupt-driven block I/O test passed" "virtio SPIs are delivered and routed through the $name"
  chk "network test passed" "the network stack runs (device interrupts, DHCP, TCP)"
  chk "locking stress test passed" "1 kHz preemption under load is stable"
  chk "init: processes, pipes, files, directories and the utilities all ok" "user programs run (system calls, timers, pipes)"
  chk "compositor: running at 800x600, input devices: 2" "the desktop is up with its input devices"
  nochk "FAILED\|exception kind" "no failure or exception in the log"
  n=$(print -r -- "$T" | grep -ac "test passed"); [[ $n == 17 ]] && print -- "ok:   all 17 kernel self-tests passed" || { print -- "FAIL: $n of 17 kernel self-tests passed"; rc=1; }
done
[[ $rc == 0 ]] && print -- "platform discovery test passed" || print -- "platform discovery test FAILED"
exit $rc
