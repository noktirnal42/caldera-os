#!/bin/zsh
# The live desktop in QEMU with injected input: boots the kernel with a virtio keyboard, tablet and mouse, drives them through QMP (tools/qemu_input.py)
# and checks the compositor's log and screendumps (tools/test-input.py). Needs a built tree and Pillow. Screenshots land in build/input/.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/input"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-input.XXXXXX")"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"
( CALDERA_MOUSE=1 CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-input.py "$LOG" "$QMP" "$OUT"
rc=$?
cp "$LOG" "$OUT/boot.log"
exit $rc
