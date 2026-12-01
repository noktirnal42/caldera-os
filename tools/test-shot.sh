#!/bin/zsh
# The screenshot tool in QEMU: /BIN/SHOT.ELF (started 4 s after boot when /ETC/SHOT.ON exists, with the screen right and nothing else) copies the desktop aside and writes /SNAP.PNG. The harness takes its own screendump
# through QEMU at the same moment, stops QEMU cleanly, reads /SNAP.PNG back from the disk image with mtools and compares the two pixel by pixel (Pillow decodes the guest's PNG)..
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/shot"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-shot.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; OFFSET=1048576
cp build/arm64/virtio-fs.img "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$OUT/boot.log" 2>/dev/null; rm -rf "$WORK"' EXIT
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/SHOT.ON; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/CALC.ON
( CALDERA_FS_PERSIST=1 CALDERA_MONITOR="$WORK/mon" CALDERA_FS_IMAGE="$IMG" CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-shot.py "$LOG" "$QMP" "$OUT" "$WORK"; rc=$?
python3 -I tools/qemu_quit.py "$WORK/mon"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2
mtype -i "$IMG@@$OFFSET" ::/SNAP.PNG > "$OUT/SNAP.PNG" 2>/dev/null
python3 -I tools/test-shot.py compare "$OUT" || rc=1
exit $rc
