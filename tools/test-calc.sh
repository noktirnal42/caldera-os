#!/bin/zsh
# The desktop calculator in QEMU: /BIN/CALC.ELF (started when /ETC/CALC.ON exists). Button clicks and typed keys are injected through QMP; the program logs every evaluation and the harness checks each against
# the independent Python reference (tools/gen_calc_vectors.py); screendumps are checked.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/calc"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-calc.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; OFFSET=1048576
cp build/arm64/virtio-fs.img "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$OUT/boot.log" 2>/dev/null; rm -rf "$WORK"' EXIT
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/CALC.ON
( CALDERA_FS_IMAGE="$IMG" CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-calc.py "$LOG" "$QMP" "$OUT"
