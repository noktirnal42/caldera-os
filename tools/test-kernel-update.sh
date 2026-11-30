#!/bin/zsh
# A kernel update from INSIDE the running system, end to end in QEMU: `update apply` downloads a signed release containing a new kernel, the running kernel
# writes it into the inactive A/B slot of the EFI System Partition over PCI (no host tool), the loader boots it on trial, and it confirms itself.
# Builds two kernels (tagged "one" and "two"), so it takes a few minutes. Needs mtools and openssl-free python3.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-kupd.XXXXXX")"
IMG="$WORK/esp.img"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; kill ${SRV:-0} 2>/dev/null || true; cp "$WORK"/*.log build/ 2>/dev/null; rm -rf "$WORK"' EXIT
rc=0
ok() { print -- "ok:   $1"; }; bad() { print -- "FAIL: $1"; rc=1; }
has() { tr -d '\r' < "$WORK/$1.log" | grep -aq -- "$2"; }
expect() { if has "$1" "$2"; then ok "$3"; else bad "$3 (log $1: $(tr -d '\r' < "$WORK/$1.log" | grep -a 'Caldera loader\|boot slot\|build \|init:' | tr '\n' '|' | cut -c1-260))"; fi; }
cfg() { mtype -i "$IMG" ::/EFI/CALDERA/BOOT.CFG 2>/dev/null | tr -d '\r'; }
run() { # label fsimage seconds-limit : boot, wait for init to finish, quit QEMU cleanly
  local sock="$WORK/mon.$1"
  ( CALDERA_MONITOR="$sock" CALDERA_ESP_IMAGE="$IMG" CALDERA_FS_IMAGE="$2" zsh tools/run-qemu-arm64.sh > "$WORK/$1.log" 2>&1 & )
  for i in $(seq 1 $3); do has "$1" "init: processes, pipes, files, directories and the utilities all ok\|check(s) FAILED" && break; sleep 2; done
  sleep 3; python3 -I tools/qemu_quit.py "$sock"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null || true; sleep 1
}

print -- "-- building two kernels (tags one and two)"
CALDERA_BUILD_TAG=two zsh tools/build-arm64.sh > /dev/null 2>&1; cp "$OUT/esp/EFI/CALDERA/KERNEL.BIN" "$WORK/kernel-two.bin"
CALDERA_BUILD_TAG=one zsh tools/build-arm64.sh > /dev/null 2>&1
cmp -s "$WORK/kernel-two.bin" "$OUT/esp/EFI/CALDERA/KERNEL.BIN" && { print -- "FAIL: the two kernels are identical"; exit 1; }
zsh tools/package-arm64.sh "$IMG" > /dev/null
python3 -I tools/make-update.py genkey "$WORK/vendor.seed" > "$WORK/vendor.pub"
python3 -I tools/make-update.py build "$WORK/rel" 2.0.0 5 stable --key "$WORK/vendor.seed" --kernel "$WORK/kernel-two.bin"
cp "$OUT/virtio-fs.img" "$WORK/fs-update.img"; cp "$OUT/virtio-fs.img" "$WORK/fs-plain.img"; OFFSET=1048576
print "server=http://10.0.2.2:18083\nauto=off" > "$WORK/update.cfg"; print -n x > "$WORK/marker"
mcopy -i "$WORK/fs-update.img@@$OFFSET" "$WORK/update.cfg" ::/ETC/UPDATE.CFG; mcopy -i "$WORK/fs-update.img@@$OFFSET" "$WORK/vendor.pub" ::/ETC/UPDATE.KEY; mcopy -i "$WORK/fs-update.img@@$OFFSET" "$WORK/marker" ::/ETC/KUPDATE.ON
python3 -I -m http.server 18083 --bind 127.0.0.1 --directory "$WORK/rel" > "$WORK/server.log" 2>&1 &
SRV=$!; sleep 1

print -- "-- boot 1: kernel one (legacy layout, no BOOT.CFG) pulls the signed release and stages kernel two"
run b1 "$WORK/fs-update.img" 150
expect b1 "build one" "boot 1 runs kernel one"
expect b1 "EFI System Partition mounted over PCI (writable)" "the kernel mounted the ESP over PCI"
expect b1 "kernel staged in slot B on trial" "update staged the new kernel in slot B"
expect b1 "init: kernel update staged" "init saw the update succeed"
if cfg | grep -aq "trial B" && cfg | grep -aq "tries 3" && cfg | grep -aq "hash A" && cfg | grep -aq "hash B"; then ok "BOOT.CFG now has a trial B with 3 boots and hashes for both slots"; else bad "BOOT.CFG: $(cfg | tr '\n' '|')"; fi
mcopy -i "$IMG" ::/EFI/CALDERA/KERNELB.BIN "$WORK/stagedB.bin" 2>/dev/null; cmp -s "$WORK/stagedB.bin" "$WORK/kernel-two.bin" && ok "KERNELB.BIN on the ESP is byte-identical to the released kernel" || bad "KERNELB.BIN differs from the release"
mcopy -i "$IMG" ::/EFI/CALDERA/KERNELA.BIN "$WORK/stagedA.bin" 2>/dev/null; cmp -s "$WORK/stagedA.bin" "$OUT/esp/EFI/CALDERA/KERNEL.BIN" && ok "KERNELA.BIN is the original kernel" || bad "KERNELA.BIN differs"

print -- "-- boot 2: the loader boots kernel two on trial, and it confirms itself"
run b2 "$WORK/fs-plain.img" 150
expect b2 "booting slot B (TRIAL, 2 tries left" "the loader booted slot B on trial"
expect b2 "build two" "boot 2 runs kernel two"
expect b2 "boot slot B (TRIAL" "the kernel knows it is on trial"
expect b2 "init: booted slot B on trial" "init sees the trial boot"
expect b2 "init: kernel confirmed: slot B is now the active kernel" "init confirmed it after a clean run"
cfg | grep -aq "active B" && ok "BOOT.CFG says active B" || bad "BOOT.CFG: $(cfg | tr '\n' '|')"
cfg | grep -aq "trial" && bad "the trial is still recorded" || ok "the trial entry is gone"

print -- "-- boot 3: slot B is simply the active kernel now"
run b3 "$WORK/fs-plain.img" 150
expect b3 "booting slot B (active)" "the loader boots B as the active slot"; expect b3 "build two" "boot 3 runs kernel two"
has b3 "init: booted slot B on trial" && bad "boot 3 claims to be a trial" || ok "boot 3 is not a trial"
[[ $rc == 0 ]] && print -- "kernel update from inside the system passed" || print -- "kernel update test FAILED"
exit $rc
