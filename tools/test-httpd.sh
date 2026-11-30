#!/bin/zsh
# End-to-end web-server test: boot the guest with a marker file that makes init start /BIN/HTTPD.ELF, forward a host port to it, and
# fetch pages with the host's curl (an independent client). Checks status codes, byte-exact bodies (a text file, a 60+ KB binary, a
# listing), path-traversal refusal, a 404 and a 405, then asks the server to quit and checks the guest finished cleanly.
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
PORT="${CALDERA_HTTPD_HOST_PORT:-18090}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-httpd.XXXXXX")"
IMG="$WORK/fs.img"
LOG="$WORK/boot.log"
cp "$OUT/virtio-fs.img" "$IMG"
OFFSET=1048576                                   # the same fixed partition offset the build script uses
print -n x > "$WORK/marker"
mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/HTTPD.ON
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
( CALDERA_FS_IMAGE="$IMG" CALDERA_HOSTFWD="$PORT" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 120); do grep -aq "httpd: listening on port 8080" "$LOG" && break; sleep 1; done
grep -aq "httpd: listening on port 8080" "$LOG" || { print -u2 "FAIL: the guest web server never started"; tail -5 "$LOG" >&2; exit 1; }
sleep 1
BASE="http://127.0.0.1:$PORT"
fail() { print -u2 "FAIL: $1"; cp "$LOG" /tmp/httpd-fail.log 2>/dev/null; exit 1; }
curl -sS --max-time 20 -o "$WORK/test.sh" -w "%{http_code}" "$BASE/ETC/TEST.SH" > "$WORK/code1"
[[ "$(cat "$WORK/code1")" == 200 ]] || fail "GET /ETC/TEST.SH did not return 200"
cmp "$WORK/test.sh" "$ROOT_DIR/user/etc/test.sh" || fail "the served script differs from the original"
curl -sS --max-time 30 -o "$WORK/init.elf" -w "%{http_code} %{content_type} %{size_download}" "$BASE/BIN/INIT.ELF" > "$WORK/code2"
read -r c2 t2 s2 < "$WORK/code2" || true
[[ "$c2" == 200 && "$t2" == application/octet-stream ]] || fail "GET /BIN/INIT.ELF returned '$c2 $t2'"
cmp "$WORK/init.elf" "$OUT/user/init.elf" || fail "the served binary differs from the original ($s2 bytes)"
[[ "$(curl -sS --max-time 20 -o /dev/null -w '%{http_code}' "$BASE/NOSUCH")" == 404 ]] || fail "a missing file was not a 404"
[[ "$(curl -sS --max-time 20 -o /dev/null -w '%{http_code}' --path-as-is "$BASE/ETC/../BIN/INIT.ELF")" == 400 ]] || fail "path traversal was not refused"
[[ "$(curl -sS --max-time 20 -o /dev/null -w '%{http_code}' -X POST -d x "$BASE/ETC/TEST.SH")" == 405 ]] || fail "POST was not refused"
curl -sS --max-time 20 "$BASE/BIN/" | grep -q "INIT.ELF" || fail "the directory listing lacks INIT.ELF"
[[ "$(curl -sS --max-time 20 "$BASE/quit")" == bye ]] || fail "/quit did not answer"
for i in $(seq 1 60); do grep -aq "httpd: quit requested" "$LOG" && break; sleep 1; done
sleep 8
tr -d '\r' < "$LOG" | grep -a "httpd:" | cut -c1-100
tr -d '\r' < "$LOG" | grep -aq "init: processes, pipes, files, directories and the utilities all ok" || fail "init did not finish cleanly after the web server stopped"
print "web server end-to-end test passed (guest served $s2 bytes of binary correctly to a host client)"
