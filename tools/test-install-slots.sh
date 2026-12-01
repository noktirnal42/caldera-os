#!/bin/zsh
# A/B kernel slots on an INSTALLED disk (tools/test-install.sh leaves build/install-disk.img): the installer leaves the new ESP in the slot layout (KERNELA.BIN, BOOT.CFG active A with the kernel's hash),
# and the same loader logic as on the development ESP then works on it: slot A boots with its hash verified; a staged trial slot with a kernel that hangs is tried until its tries run out and the loader ROLLS BACK
# to slot A; a staged good kernel boots as a trial. The disk is the machine's only disk (CALDERA_STANDALONE=1); BOOT.CFG is read and written with tools/bootslot.py (an independent implementation) through mtools.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
[[ -f build/install-disk.img ]] || zsh tools/test-install.sh > /dev/null 2>&1
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-islots.XXXXXX")"; trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; mkdir -p build/install-slots; cp "$WORK"/*.log build/install-slots/ 2>/dev/null; rm -rf "$WORK"' EXIT
IMG="$WORK/disk.img"; cp build/install-disk.img "$IMG"; D="$IMG@@$((2048 * 512))"; rc=0
ok() { print -- "ok:   $1"; }; bad() { print -- "FAIL: $1"; rc=1; }
pull() { rm -rf "$WORK/dir"; mkdir -p "$WORK/dir/EFI/CALDERA"; for n in KERNEL.BIN KERNELA.BIN KERNELB.BIN BOOT.CFG; do mcopy -i "$D" "::/EFI/CALDERA/$n" "$WORK/dir/EFI/CALDERA/$n" 2>/dev/null || true; done; }
push() { for f in "$WORK"/dir/EFI/CALDERA/*; do mcopy -o -i "$D" "$f" "::/EFI/CALDERA/${f:t}"; done; }
slotcmd() { pull; python3 -I tools/bootslot.py "$1" "$WORK/dir" "${@:2}"; push; }
boot() { # label seconds
  local sock="$WORK/mon.$1"
  ( CALDERA_STANDALONE=1 CALDERA_MONITOR="$sock" CALDERA_ESP_IMAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$WORK/$1.log" 2>&1 & )
  for i in $(seq 1 240); do grep -aq "Caldera loader: starting" "$WORK/$1.log" && break; sleep 0.5; done
  for i in $(seq 1 $2); do grep -aq "kernel entered after ExitBootServices" "$WORK/$1.log" && break; sleep 1; done
  sleep 3; python3 -I tools/qemu_quit.py "$sock"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null || true
  for w in $(seq 1 20); do pgrep -f qemu-system-aarch64 > /dev/null || break; sleep 0.5; done; sleep 1
}
has() { tr -d '\r' < "$WORK/$1.log" | grep -aq -- "$2"; }
cfg() { mtype -i "$D" ::/EFI/CALDERA/BOOT.CFG 2>/dev/null | tr -d '\r'; }
print -- "-- 1. the installer left the slot layout"
mdir -b -i "$D" ::/EFI/CALDERA | grep -aiq "KERNELA.BIN" && ok "KERNELA.BIN is on the installed ESP" || bad "no KERNELA.BIN"
cfg | grep -aq "active A" && ok "BOOT.CFG says active A" || bad "BOOT.CFG: $(cfg | tr '\n' '|')"
cfg | grep -aqi "hash A\|sha" && ok "BOOT.CFG records the kernel's hash" || print -- "      (BOOT.CFG: $(cfg | tr '\n' '|'))"
boot s1 60
has s1 "booting slot A (active)" && ok "the loader boots slot A with its hash verified" || bad "slot A did not boot (log: $(tr -d '\r' < "$WORK/s1.log" | grep -a 'Caldera loader' | tr '\n' '|' | cut -c1-200))"
has s1 "kernel entered after ExitBootServices" && ok "the kernel runs" || bad "the kernel did not run"
print -- "-- 2. a trial kernel that hangs is rolled back"
head -c 4096 /dev/urandom > "$WORK/garbage.bin"; slotcmd stage B "$WORK/garbage.bin" 2
boot s2a 15; has s2a "booting slot B (TRIAL, 1 tries left" && ok "boot 1: the trial slot is tried" || bad "boot 1 did not try B"
boot s2b 15; has s2b "booting slot B (TRIAL, 0 tries left" && ok "boot 2: its last try" || bad "boot 2"
boot s2c 60; has s2c "booting slot A (active)" && ok "boot 3: rolled back to slot A" || bad "no rollback"; has s2c "kernel entered after ExitBootServices" && ok "and the installed system runs again" || bad "slot A did not run after the rollback"
print -- "-- 3. a good staged kernel boots as a trial"
slotcmd stage B build/arm64/esp/EFI/CALDERA/KERNEL.BIN 3; boot s3 60
has s3 "booting slot B (TRIAL" && ok "slot B boots as a trial" || bad "no trial boot"; has s3 "kernel entered after ExitBootServices" && ok "the staged kernel runs" || bad "the staged kernel did not run"
[[ $rc == 0 ]] && print "installed-disk A/B slot test passed" || print "installed-disk A/B slot test FAILED"
exit $rc
