#!/bin/zsh
# The package launcher in QEMU, with capability enforcement: /BIN/LAUNCH.ELF (started by /ETC/LAUNCH.ON) lists the installed packages and starts the chosen one through `pkg run`, which verifies it and starts it with
# exactly the capabilities its SIGNED manifest declares. Three packages share a payload (the GUI demo): GDOK declares "gui,debug" and gets its window; GDNO declares only "debug" and is refused a window by the
# kernel (the same program, one capability fewer); BADP has a file that was changed after signing and is not started at all. The packages are placed on the disk the way `pkg install` leaves them (files under /APPS/NAME
# and the signed header, manifest and signature in /ETC/PKG/NAME.REC; `pkg verify` re-checks all of it), signed by tools/capp.py.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/launch"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-launch.XXXXXX")"; trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
IMG="$WORK/fs.img"; OFFSET=1048576; D="$IMG@@$OFFSET"; rc=0; C="python3 -I tools/capp.py"
ok() { print -- "ok:   $1"; }; bad() { print -- "FAIL: $1"; rc=1; }
cp build/arm64/virtio-fs.img "$IMG"; SEED="$WORK/s.seed"; PUB="$($=C genkey "$SEED")"; print "$PUB" > "$WORK/pkg.key"
mcopy -o -i "$D" "$WORK/pkg.key" ::/ETC/PKG.KEY; print -n x > "$WORK/m"; mcopy -o -i "$D" "$WORK/m" ::/ETC/LAUNCH.ON
mmd -i "$D" ::/APPS ::/ETC/PKG
place() { # NAME CAPS
  local n=$1 caps=$2; $=C build "$WORK/$n.cap" $n 1 "$SEED" --caps $caps $n.ELF=build/arm64/user/gdemo.elf
  mmd -i "$D" ::/APPS/$n; mcopy -o -i "$D" build/arm64/user/gdemo.elf "::/APPS/$n/$n.ELF"
  local mlen=$(python3 -c "import struct;print(struct.unpack('<I',open('$WORK/$n.cap','rb').read(8)[4:8])[0])"); head -c $((8 + mlen + 64)) "$WORK/$n.cap" > "$WORK/$n.REC"; mcopy -o -i "$D" "$WORK/$n.REC" "::/ETC/PKG/$n.REC"
}
place GDOK gui,debug; place GDNO debug; place BADP gui,debug
printf 'X' | dd of="$WORK/bad.bin" 2>/dev/null; cp build/arm64/user/gdemo.elf "$WORK/tampered.elf"; printf '\x99' | dd of="$WORK/tampered.elf" bs=1 seek=300 conv=notrunc 2>/dev/null; mcopy -o -i "$D" "$WORK/tampered.elf" ::/APPS/BADP/BADP.ELF
LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; MON="$WORK/mon"
( CALDERA_QMP="$QMP" CALDERA_MONITOR="$MON" CALDERA_FS_IMAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-launch.py "$LOG" "$QMP" "$OUT" || rc=1
python3 -I tools/qemu_quit.py "$MON"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2; cp "$LOG" "$OUT/boot.log"
[[ $rc == 0 ]] && print "launcher test passed" || print "launcher test FAILED"
exit $rc
