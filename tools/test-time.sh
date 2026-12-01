#!/bin/zsh
# Time zones, leap seconds, clock slewing and authenticated NTP, end to end in QEMU. A host-side Python harness (tools/test-time.py) plays fourteen NTP servers (good,
# wrong key, downgraded, NAK, tampered, replayed, SHA-256/384/512 keys, leap indicators) and checks what the guest's init printed against Python's zoneinfo.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-time.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; OFFSET=1048576
cp "$OUT/virtio-fs.img" "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; kill ${SRV:-0} 2>/dev/null || true; cp "$LOG" "$ROOT_DIR/build/time.log" 2>/dev/null; rm -rf "$WORK"' EXIT
python3 -I tools/test-time.py prep "$WORK" || exit 1
print -n x > "$WORK/marker"
mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/TIME.ON
mcopy -i "$IMG@@$OFFSET" "$WORK/ntp.keys" ::/ETC/NTP.KEYS
mcopy -i "$IMG@@$OFFSET" "$WORK/ztest.txt" ::/ETC/ZTEST.TXT
python3 -I tools/test-time.py serve "$WORK" > "$WORK/server.log" 2>&1 &
SRV=$!; sleep 1
( CALDERA_FS_IMAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 300); do grep -aq "init: processes, pipes, files, directories and the utilities all ok\|check(s) FAILED" "$LOG" && break; sleep 2; done
for i in $(seq 1 40); do grep -aq " IST  LIVE" "$LOG" && break; sleep 2; done    # the desktop starts after the boot tests: wait for its first top-bar line (a fixed 2 s was a race)
sleep 1
tr -d '\r' < "$LOG" | grep -a "init: slew\|init: leap\|init: date showed\|init: time ok\|FAILED" | cut -c1-200
python3 -I tools/test-time.py verify "$WORK" "$LOG"
rc=$?
grep -ac "test passed" "$LOG" | sed 's/^/test passed lines: /'
exit $rc
