#!/bin/zsh
# The desktop activity monitor in QEMU: /BIN/MON.ELF (started when /ETC/MON.ON exists) alongside a terminal (/ETC/TERM.ON) so there is more than one process to list. Sorting by key and by clicking a
# column heading, selection, and the numbers in the header are checked from the program's log and from screendumps; a command started in the terminal appears in the list.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/mon"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-mon.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; OFFSET=1048576
cp build/arm64/virtio-fs.img "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$OUT/boot.log" 2>/dev/null; rm -rf "$WORK"' EXIT
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/MON.ON; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/TERM.ON
( CALDERA_FS_IMAGE="$IMG" CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-mon.py "$LOG" "$QMP" "$OUT"
