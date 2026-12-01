#!/bin/zsh
# USB hot-plug: devices are added to and removed from a running xHCI controller (QMP device_add/device_del) and the desktop follows. Needs a built tree.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-hot.XXXXXX")"
LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$ROOT_DIR/build/usb-hotplug.log" 2>/dev/null; rm -rf "$WORK"' EXIT
( CALDERA_NO_INPUT=1 CALDERA_USB=bare CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-usb-hotplug.py "$LOG" "$QMP"
