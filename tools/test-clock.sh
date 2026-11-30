#!/bin/zsh
# The wall clock end to end in QEMU: the guest's clock comes from the RTC (compared with the host's clock), advances, can only be set with the TIME right,
# and `ntp -s` sets it from host-side SNTP servers (a good one with a one-day skew; a spoofed reply, a stratum-0 kiss of death and a silent server are rejected).
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-clock.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; OFFSET=1048576
cp "$OUT/virtio-fs.img" "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; kill ${SRV:-0} 2>/dev/null || true; rm -rf "$WORK"' EXIT
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/NTP.ON
cat > "$WORK/ntpserver.py" <<'PY'
import socket, struct, threading, time
NTP0 = 2208988800
def fixed(t): s = int(t); return ((s + NTP0) << 32) | int((t - s) * (1 << 32))
def serve(port, mode):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", port)); s.settimeout(120)
    try:
        while True:
            d, a = s.recvfrom(512)
            now = time.time()
            t1 = struct.unpack(">Q", d[40:48])[0]
            skew = 86400 if mode in ("good", "kod", "spoof") else 0
            origin = t1 if mode != "spoof" else t1 ^ 0x1234
            stratum = 2 if mode != "kod" else 0
            pkt = struct.pack(">BBbb", (0 << 6) | (4 << 3) | 4, stratum, 6, -20) + bytes(4) * 2 + b"LOCL" + bytes(8) + struct.pack(">QQQ", origin, fixed(now + skew), fixed(time.time() + skew))
            s.sendto(pkt, a)
    except socket.timeout: pass
for port, mode in ((12300, "good"), (12301, "spoof"), (12302, "kod")): threading.Thread(target=serve, args=(port, mode), daemon=True).start()
print("ready", flush=True)
time.sleep(1000)
PY
python3 -I "$WORK/ntpserver.py" > "$WORK/server.log" 2>&1 &
SRV=$!; sleep 1
T0=$(date +%s)
( CALDERA_FS_IMAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 200); do grep -aq "init: processes, pipes, files, directories and the utilities all ok\|check(s) FAILED" "$LOG" && break; sleep 2; done
T1=$(date +%s); sleep 2
tr -d '\r' < "$LOG" | grep -a "real-time clock\|init: clock\|init: ntp\|ntp:\|FAILED" | cut -c1-170
rc=0
line=$(tr -d '\r' < "$LOG" | grep -a "^init: clock unix=" | head -1); U=${${line#*unix=}%% *}
if [[ -n "$U" && $U -ge $((T0 - 3)) && $U -le $((T1 + 3)) ]]; then print "ok:   the guest's boot-time clock ($U) lies inside the host's window [$T0, $T1]"; else print "FAIL: guest clock '$U' is outside the host window [$T0, $T1]"; rc=1; fi
grep -aq "init: clock ok" "$LOG" || { print "FAIL: the guest clock checks did not all pass"; rc=1; }
line=$(tr -d '\r' < "$LOG" | grep -a "^init: ntp clock unix=" | head -1); N=${${line#*unix=}%% *}
if [[ -n "$N" && $N -ge $((T0 + 86400 - 5)) && $N -le $((T1 + 86400 + 5)) ]]; then print "ok:   after ntp -s the guest clock ($N) is the server's time (host time + one day)"; else print "FAIL: ntp-set clock '$N' is not host+1 day in [$((T0+86400)), $((T1+86400))]"; rc=1; fi
grep -aq "init: ntp ok" "$LOG" || { print "FAIL: the ntp checks did not all pass"; rc=1; }
grep -aq "does not echo our request" "$LOG" || { print "FAIL: the spoofed reply was not refused for that reason"; rc=1; }
grep -aq "kiss of death" "$LOG" || { print "FAIL: the kiss of death was not refused for that reason"; rc=1; }
grep -ac "test passed" "$LOG" | sed 's/^/test passed lines: /'
[[ $rc == 0 ]] && print "clock test passed (RTC, NTP, rejection of spoofed and refused replies)" || print "clock test FAILED"
exit $rc
