#!/bin/zsh
# End-to-end Tether interoperability test between the guest's C implementation and an independent Python one (tools/tether_peer.py):
#   A. host Python client -> guest tetherd (wrong pinned key, unauthorised user, a command, a 600-byte file relayed intact)
#   B. guest `tether` client -> host Python servers (trust on first use, remembered key, changed key refused, user refused, unknown host refused)
# Needs a built tree and mtools. Run QEMU tests one at a time.
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
PORT="${CALDERA_TETHER_HOST_PORT:-18091}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-tether.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; OFFSET=1048576
cp "$OUT/virtio-fs.img" "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; kill ${SRV:-0} 2>/dev/null || true; rm -rf "$WORK"' EXIT
HOSTPUB="$(python3 -I tools/tether_peer.py genkey "$WORK/host.seed")"   # the guest's host key, made here so the test can pin it
USERPUB="$(python3 -I tools/tether_peer.py genkey "$WORK/user.seed")"   # the Python client's user key, authorised in the guest
GUESTUSERPUB="$(python3 -I tools/tether_peer.py genkey "$WORK/guestuser.seed")"   # the guest client's user key, authorised by the Python servers
mmd -i "$IMG@@$OFFSET" ::/ETC/TETHER
mcopy -i "$IMG@@$OFFSET" "$WORK/host.seed" ::/ETC/TETHER/HOST.KEY
mcopy -i "$IMG@@$OFFSET" "$WORK/guestuser.seed" ::/ETC/TETHER/USER.KEY
print "# authorised Tether users\n$USERPUB" > "$WORK/authorized"
mcopy -i "$IMG@@$OFFSET" "$WORK/authorized" ::/ETC/TETHER/AUTHORIZED
print -n x > "$WORK/marker"
mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/TETHERD.ON
mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/TETHERC.ON
python3 -I tools/tether_peer.py servers "$GUESTUSERPUB" > "$WORK/servers.log" 2>&1 &
SRV=$!
sleep 1
( CALDERA_FS_IMAGE="$IMG" CALDERA_HOSTFWD="$PORT" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 150); do grep -aq "tetherd: listening on port 8080" "$LOG" && break; sleep 1; done
grep -aq "tetherd: listening on port 8080" "$LOG" || { print -u2 "FAIL: tetherd never started"; tr -d '\r' < "$LOG" | tail -8 >&2; exit 1; }
sleep 1
rc=0
python3 -I tools/tether_peer.py client "$PORT" "$HOSTPUB" "$WORK/user.seed" || rc=1
for i in $(seq 1 100); do grep -aq "init: processes, pipes, files, directories and the utilities all ok\|check(s) FAILED" "$LOG" && break; sleep 2; done
sleep 2
tr -d '\r' < "$LOG" | grep -a "tetherd:\|tether:\|init: tether\|FAILED" | cut -c1-160
grep -aq "init: tetherd served a session" "$LOG" || { print "FAIL: the guest did not report serving a session"; rc=1; }
grep -aq "init: tether client ok" "$LOG" || { print "FAIL: the guest tether client checks did not all pass"; rc=1; }
grep -aq "init: processes, pipes, files, directories and the utilities all ok" "$LOG" || { print "FAIL: init did not finish cleanly"; rc=1; }
grep -ac "test passed" "$LOG" | sed 's/^/test passed lines: /'
[[ $rc == 0 ]] && print "tether interoperability test passed (Python <-> guest in both directions)" || print "tether interoperability test FAILED"
exit $rc
