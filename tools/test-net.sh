#!/bin/zsh
# End-to-end network test: start the host echo servers, boot the kernel under QEMU's user-mode network, and check
# both what the kernel reports and what the servers saw (an independent view of the TCP and UDP traffic).
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
LOG="$(mktemp "${TMPDIR:-/tmp}/caldera-net-server.XXXXXX")"
OUTLOG="$(mktemp "${TMPDIR:-/tmp}/caldera-net-boot.XXXXXX")"
python3 -I tools/net-test-servers.py "$LOG" &
SERVER=$!
trap 'kill $SERVER 2>/dev/null || true; pkill -f qemu-system-aarch64 2>/dev/null || true; rm -f "$LOG" "$OUTLOG"' EXIT
sleep 1
( zsh tools/run-qemu-arm64.sh > "$OUTLOG" 2>&1 & )
sleep "${CALDERA_NET_BOOT_SECONDS:-95}"
pkill -f qemu-system-aarch64 || true
tr -d '\r' < "$OUTLOG" | grep -a "CALDERA ARM64: network" | cut -c1-220
print -- "-- what the host servers saw:"
cat "$LOG"
grep -q "tcp session: echoed 20000 bytes, guest closed cleanly=True" "$LOG" || { print -u2 "FAIL: the host did not see a clean 20000-byte TCP session"; exit 1; }
grep -q "http: GET /big -> 200, 100000 bytes" "$LOG" || { print -u2 "FAIL: the host did not serve the 100 KB page"; exit 1; }
grep -q "http: GET /chunked" "$LOG" || { print -u2 "FAIL: the host did not serve the chunked page"; exit 1; }
[[ $(grep -c "^udp echo" "$LOG") -ge 5 ]] || { print -u2 "FAIL: the host saw fewer than 5 UDP datagrams"; exit 1; }
tr -d '\r' < "$OUTLOG" | grep -aq "init: sockets: udp echo ok" || { print -u2 "FAIL: a user program did not complete the UDP echo through the socket calls"; exit 1; }
tr -d '\r' < "$OUTLOG" | grep -aq "init: sockets: tcp echo ok" || { print -u2 "FAIL: a user program did not complete the TCP echo through the socket calls"; exit 1; }
grep -q "echoed 5000 bytes" "$LOG" || { print -u2 "FAIL: the host did not see the 5000-byte TCP session from the user program"; exit 1; }
tr -d '\r' < "$OUTLOG" | grep -aq "init: sockets: http fetch ok" || { print -u2 "FAIL: the user-space HTTP client did not pass"; exit 1; }
tr -d '\r' < "$OUTLOG" | grep -aq "network: ipv6 slaac=0x0000000000000001 global=0x000000000000FEC0.*ping6=0x0000000000000001" || { print -u2 "FAIL: no IPv6 address from the router advertisement, or no ICMPv6 echo reply from the gateway"; exit 1; }
tr -d '\r' < "$OUTLOG" | grep -aq "network test passed" || { print -u2 "FAIL: the kernel did not report success"; exit 1; }
print "network end-to-end test passed (kernel and host agree)"
