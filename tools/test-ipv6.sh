#!/bin/zsh
# IPv6 from user space in QEMU (the DNS part needs internet): ping6 to the gateway (ICMPv6 + neighbour discovery against QEMU's slirp), a DNS query over IPv6 to QEMU's resolver, and UDP datagrams over
# IPv6 echoed by a Python server on the host (QEMU maps the guest's fec0::2 to the host's ::1).
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-ipv6.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; OFFSET=1048576
cp "$OUT/virtio-fs.img" "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; kill ${SRV:-0} ${SRV2:-0} ${SRV3:-0} 2>/dev/null || true; cp "$LOG" "$ROOT_DIR/build/ipv6.log" 2>/dev/null; rm -rf "$WORK"' EXIT
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/NET6.ON
cat > "$WORK/echo6.py" <<'PY'
import socket
s = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM); s.bind(("::1", 18650)); s.settimeout(240)
print("ready", flush=True)
try:
    while True:
        d, a = s.recvfrom(2048); s.sendto(d, a)
except socket.timeout: pass
PY
cat >> "$WORK/echo6.py" <<'PY'
PY
python3 -I "$WORK/echo6.py" > "$WORK/server.log" 2>&1 &
cat > "$WORK/tcp6.py" <<'PY'
import socket, threading
s = socket.socket(socket.AF_INET6, socket.SOCK_STREAM); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("::1", 18651)); s.listen(4); s.settimeout(240)
print("ready", flush=True)
def serve(c):
    c.settimeout(10)
    try:
        while True:
            d = c.recv(4096)
            if not d: break
            c.sendall(d)
    except OSError: pass
    c.close()
try:
    while True:
        c, a = s.accept(); threading.Thread(target=serve, args=(c,), daemon=True).start()
except socket.timeout: pass
PY
python3 -I "$WORK/tcp6.py" > "$WORK/server2.log" 2>&1 &
SRV2=$!
cat > "$WORK/http6.py" <<'PY'
import http.server, socket
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"hello over ipv6 http!\n" if self.path == "/hello" else b"nope\n"
        self.send_response(200 if self.path == "/hello" else 404); self.send_header("Content-Length", str(len(body))); self.send_header("Connection", "close"); self.end_headers(); self.wfile.write(body)
    def log_message(self, *a): pass
class S(http.server.HTTPServer): address_family = socket.AF_INET6
S(("::1", 18653), H).serve_forever()
PY
python3 -I "$WORK/http6.py" > "$WORK/server3.log" 2>&1 &
SRV3=$!
SRV=$!; sleep 1
( CALDERA_FS_IMAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 200); do grep -aq "init: processes, pipes, files, directories and the utilities all ok\|check(s) FAILED" "$LOG" && break; sleep 2; done
sleep 2
tr -d '\r' < "$LOG" | grep -a "init: ping6\|init: host\|reply from\|has address\|FAILED" | cut -c1-160
rc=0
grep -aq "init: ipv6 ok" "$LOG" && print "ok:   every IPv6 check in the guest passed (global address, ping6, DNS over IPv6, UDP echo over IPv6, TCP echo over IPv6, an AAAA lookup, an HTTP fetch from an IPv6 literal)" || { print "FAIL: the IPv6 checks did not all pass"; rc=1; }
grep -aq "FAILED" "$LOG" && { print "FAIL: FAILED lines in the log"; rc=1; }
grep -ac "test passed" "$LOG" | sed 's/^/test passed lines: /'
[[ $rc == 0 ]] && print "IPv6 user-space test passed" || print "IPv6 user-space test FAILED"
exit $rc
