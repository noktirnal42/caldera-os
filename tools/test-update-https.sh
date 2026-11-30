#!/bin/zsh
# End-to-end: `update apply` pulls a SIGNED release over HTTPS (TLS 1.3, certificate validated) from a host s_server in GitHub's flat asset layout, and (if the
# host has internet access) `fetch` follows a real github.com redirect across two TLS hosts using the public root store.
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-uhttps.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; OFFSET=1048576
cp "$OUT/virtio-fs.img" "$IMG"
trap 'cp "$LOG" "$ROOT_DIR/build/uhttps.log" 2>/dev/null; cp "$WORK/s1.log" "$ROOT_DIR/build/uhttps-server.log" 2>/dev/null; pkill -f qemu-system-aarch64 2>/dev/null || true; kill ${S1:-0} 2>/dev/null || true; rm -rf "$WORK"' EXIT
python3 -I tools/make_test_pki.py "$WORK/pki"
python3 -I tools/make-trust.py "$WORK/real.bin" "$(python3 -c 'import certifi;print(certifi.where())')" 2>/dev/null | tail -1
cat "$WORK/pki/trust.bin" "$WORK/real.bin" > "$WORK/trust-all.bin"
python3 -I tools/make-update.py genkey "$WORK/vendor.seed" > "$WORK/vendor.pub"
print "a file from an https release" > "$WORK/newfile.txt"
python3 -I tools/make-update.py build "$WORK/rel" 1.0.0 3 stable --key "$WORK/vendor.seed" --replace "/ETC/NEWFILE.TXT=$WORK/newfile.txt"
cp "$WORK/rel/manifest.txt" "$WORK/pki/manifest.txt"; cp "$WORK/rel/files/ETC/NEWFILE.TXT" "$WORK/pki/ETC-NEWFILE.TXT"      # GitHub release assets are flat
mcopy -i "$IMG@@$OFFSET" "$WORK/trust-all.bin" ::/ETC/TRUST.BIN
mcopy -i "$IMG@@$OFFSET" "$WORK/vendor.pub" ::/ETC/UPDATE.KEY
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/UPDATEHTTPS.ON; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/GHREAL.ON
cd "$WORK/pki"
openssl s_server -accept 18443 -cert good.chain.pem -key good.key.pem -tls1_3 -ciphersuites TLS_CHACHA20_POLY1305_SHA256 -groups X25519 -WWW -quiet > "$WORK/s1.log" 2>&1 < /dev/null &
S1=$!
cd "$ROOT_DIR"; sleep 1
( CALDERA_FS_IMAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 240); do grep -aq "init: processes, pipes, files, directories and the utilities all ok\|check(s) FAILED" "$LOG" && break; sleep 2; done
sleep 2
tr -d '\r' < "$LOG" | grep -a "update:\|fetch:\|init: update over\|init: github\|FAILED" | cut -c1-170 | head -20
rc=0
grep -aq "init: update over https ok" "$LOG" || { print "FAIL: the update over https did not complete"; rc=1; }
grep -aq "manifest signature verified" "$LOG" || { print "FAIL: the signature was not verified"; rc=1; }
grep -aq "init: processes, pipes, files, directories and the utilities all ok" "$LOG" || { print "FAIL: init did not finish cleanly"; rc=1; }
grep -a "init: github redirect" "$LOG" | tr -d '\r'
[[ $rc == 0 ]] && print "update over https test passed (TLS 1.3, signed manifest, flat release layout)" || print "update over https test FAILED"
exit $rc
