#!/bin/zsh
# Window roles end to end in QEMU: /BIN/GBAR.ELF (started when /ETC/SHELL.ON exists, with the shell capability) takes the BAR role so the kernel's built-in top bar steps aside, opens a POPUP menu
# when its label is clicked, and the popup is dismissed by a click elsewhere. Checked on injected pointer events and on screendump pixels.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/roles"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-roles.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; OFFSET=1048576
cp build/arm64/virtio-fs.img "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$OUT/boot.log" 2>/dev/null; rm -rf "$WORK"' EXIT
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/SHELL.ON
( CALDERA_FS_IMAGE="$IMG" CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-roles.py "$LOG" "$QMP" "$OUT"
