#!/bin/zsh
# Other processors (groundwork): on a machine with 4 processors (CALDERA_SMP=4) the firmware's tables (ACPI MADT + FADT, or the device tree with its psci and cpu nodes) tell the kernel which processors exist and how to
# start them (PSCI CPU_ON over HVC); the kernel starts the three others, each one switches its MMU on with the boot processor's tables and PARKS; nothing is scheduled on them. Checked on GICv2 and GICv3, each with ACPI
# and with the device tree alone: all processors report online, and the kernel's 17 self-tests, the user programs and the desktop still pass with them parked. A one-processor machine says so.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-smp.XXXXXX")"; mkdir -p build/smp
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
rc=0
run() { # label gic noacpi smp
  local log="$WORK/$1.log"; local envs=(CALDERA_GIC=$2 CALDERA_SMP=$4 CALDERA_FS_IMAGE=build/arm64/virtio-fs.img); [[ -n "$3" ]] && envs+=(CALDERA_NO_ACPI=1)
  ( env $envs zsh tools/run-qemu-arm64.sh > "$log" 2>&1 & )
  for i in $(seq 1 120); do grep -aq "compositor: desktop session: system disk mounted" "$log" && break; sleep 2; done
  sleep 3; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2; cp "$log" "build/smp/$1.log"; T="$(tr -d '\r' < "$log")"
}
chk() { if print -r -- "$T" | grep -aq -- "$1"; then print -- "ok:   $2"; else print -- "FAIL: $2 (no '$1' in the log)"; rc=1; fi }
nochk() { if print -r -- "$T" | grep -aq -- "$1"; then print -- "FAIL: $2"; rc=1; else print -- "ok:   $2"; fi }
for spec in "v2-acpi 2 '' ACPI GICv2" "v3-acpi 3 '' ACPI GICv3" "v2-dt 2 1 'device tree' GICv2" "v3-dt 3 1 'device tree' GICv3"; do
  eval "set -- $spec"; print -- "-- 4 processors, $5 described by $4"
  run "$1" "$2" "$3" 4
  chk "SMP: processor with MPIDR 0x1 is online and parked" "processor 1 started through PSCI and parked"
  chk "SMP: processor with MPIDR 0x2 is online and parked" "processor 2 started and parked"
  chk "SMP: processor with MPIDR 0x3 is online and parked" "processor 3 started and parked"
  chk "SMP: 0x0000000000000004 of 0x0000000000000004 processors online" "all four processors are online"
  n=$(print -r -- "$T" | grep -ac "test passed"); [[ $n == 17 ]] && print -- "ok:   all 17 kernel self-tests pass with the other processors parked" || { print -- "FAIL: $n of 17 kernel self-tests passed"; rc=1; }
  chk "init: processes, pipes, files, directories and the utilities all ok" "user programs run"
  chk "compositor: running at 800x600, input devices: 2" "the desktop is up"
  nochk "FAILED\|exception kind\|did not come up\|PSCI CPU_ON refused" "no failure, exception or refused PSCI call in the log"
done
print -- "-- one processor"; run one 2 '' 1
chk "SMP: one processor" "a one-processor machine says so and starts nothing"
[[ $rc == 0 ]] && print -- "SMP bring-up test passed" || print -- "SMP bring-up test FAILED"
exit $rc
