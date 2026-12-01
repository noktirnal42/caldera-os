#!/bin/zsh
# The USB HID path: the same injected-input test as tools/test-input.sh, but the devices are a keyboard, tablet and mouse behind a USB HUB on an xHCI controller (no virtio-input).
# Needs a built tree and Pillow. Screenshots land in build/usb/.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/usbhub"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-input.XXXXXX")"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"
( CALDERA_NO_INPUT=1 CALDERA_USB_HUB=1 CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-input.py "$LOG" "$QMP" "$OUT"
rc=$?
cp "$LOG" "$OUT/boot.log"
exit $rc
