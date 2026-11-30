#!/bin/zsh
# End-to-end HTTPS test: the guest's `fetch https://...` talks TLS 1.3 to OpenSSL's s_server on the host (through QEMU's network) and validates the
# certificate against /ETC/TRUST.BIN: a good page, a wrong host name, an untrusted authority, a 200 KB download, and the certificate dates with a clock.
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-https.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; OFFSET=1048576
cp "$OUT/virtio-fs.img" "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; kill ${S1:-0} ${S2:-0} ${S3:-0} 2>/dev/null || true; rm -rf "$WORK"' EXIT
python3 -I tools/make_test_pki.py "$WORK/pki"
mcopy -i "$IMG@@$OFFSET" "$WORK/pki/trust.bin" ::/ETC/TRUST.BIN
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/HTTPS.ON
cd "$WORK/pki"
common=(-tls1_3 -ciphersuites TLS_CHACHA20_POLY1305_SHA256 -groups X25519 -WWW -quiet)
openssl s_server -accept 18443 -cert good.chain.pem -key good.key.pem $common > "$WORK/s1.log" 2>&1 < /dev/null &
S1=$!
openssl s_server -accept 18445 -cert stale.chain.pem -key stale.key.pem $common > "$WORK/s3.log" 2>&1 < /dev/null &
S3=$!
openssl s_server -accept 18444 -cert evil.chain.pem -key evil.key.pem $common > "$WORK/s2.log" 2>&1 < /dev/null &
S2=$!
cd "$ROOT_DIR"; sleep 1
( CALDERA_FS_IMAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 200); do grep -aq "init: processes, pipes, files, directories and the utilities all ok\|check(s) FAILED" "$LOG" && break; sleep 2; done
sleep 2
tr -d '\r' < "$LOG" | grep -a "fetch: TLS\|fetch: warning\|init: https\|FAILED" | sort | uniq -c | cut -c1-170
rc=0
grep -aq "init: https ok" "$LOG" || { print "FAIL: the guest did not complete the HTTPS scenario"; rc=1; }
grep -aq "different host name" "$LOG" || { print "FAIL: the wrong host name was not refused for that reason"; rc=1; }
grep -aq "not issued by a trusted authority" "$LOG" || { print "FAIL: the untrusted authority was not refused for that reason"; rc=1; }
grep -aq "certificate has expired" "$LOG" || { print "FAIL: the expired certificate was not refused for that reason"; rc=1; }
grep -aq "init: processes, pipes, files, directories and the utilities all ok" "$LOG" || { print "FAIL: init did not finish cleanly"; rc=1; }
grep -ac "test passed" "$LOG" | sed 's/^/test passed lines: /'
[[ $rc == 0 ]] && print "https end-to-end test passed (guest fetch over TLS 1.3 with certificate validation)" || print "https end-to-end test FAILED"
exit $rc
