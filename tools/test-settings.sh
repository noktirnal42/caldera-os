#!/bin/zsh
# The desktop settings app in QEMU: /BIN/SETTINGS.ELF (started when /ETC/SETTINGS.ON exists). Keys and mouse events injected through QMP filter and apply time zones (through /BIN/TZ.ELF and the kernel's
# zone code), switch pages, and the program logs each step; screendumps are checked; after QEMU stops cleanly mtools reads /ETC/TZ from the disk image to confirm the zone was remembered.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/settings"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-settings.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; OFFSET=1048576
cp build/arm64/virtio-fs.img "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$OUT/boot.log" 2>/dev/null; rm -rf "$WORK"' EXIT
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/SETTINGS.ON
( CALDERA_FS_PERSIST=1 CALDERA_MONITOR="$WORK/mon" CALDERA_FS_IMAGE="$IMG" CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-settings.py "$LOG" "$QMP" "$OUT"; rc=$?
python3 -I tools/qemu_quit.py "$WORK/mon"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2
TZ_ON_DISK="$(mtype -i "$IMG@@$OFFSET" ::/ETC/TZ 2>/dev/null | tr -d '\r\n')"
if [[ "$TZ_ON_DISK" == "Asia/Tokyo" ]]; then print -- "ok:   /ETC/TZ on the disk image says Asia/Tokyo (the last zone applied), so the next boot keeps it"; else print -- "FAIL: /ETC/TZ on the disk is '$TZ_ON_DISK'"; rc=1; fi
exit $rc
