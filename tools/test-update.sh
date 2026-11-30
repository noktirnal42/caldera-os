#!/bin/zsh
# End-to-end update test: serve a release (a changed script, a replaced program, a brand-new file, plus a manifest with a wrong digest) from a
# local web server, boot the guest with a marker that makes init run the update client against it, and check the result.
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-update.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; SRVLOG="$WORK/server.log"; REL="$WORK/release"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; kill ${SERVER:-0} 2>/dev/null || true; rm -rf "$WORK"' EXIT
cp "$OUT/virtio-fs.img" "$IMG"
OFFSET=1048576
cp user/etc/test.sh "$WORK/test.sh.new"; print "# updated-by-caldera-update" >> "$WORK/test.sh.new"
print "a file that did not exist" > "$WORK/newfile.txt"
python3 -I tools/make-update.py genkey "$WORK/vendor.seed" > "$WORK/vendor.pub"
python3 -I tools/make-update.py genkey "$WORK/other.seed" > /dev/null
python3 -I tools/make-update.py build "$REL" 0.9.1 7 stable --key "$WORK/vendor.seed" --other-key "$WORK/other.seed" --negative-tests \
  --replace "/ETC/TEST.SH=$WORK/test.sh.new" --replace "/BIN/ECHO.ELF=$OUT/user/hello.elf" --replace "/ETC/NEWFILE.TXT=$WORK/newfile.txt"
# key rotation scenarios (served as extra manifests; no files, only key changes). A = vendor.seed, B and C are its successors.
python3 -I tools/make-update.py genkey "$WORK/b.seed" > "$WORK/b.pub"; python3 -I tools/make-update.py genkey "$WORK/c.seed" > "$WORK/c.pub"
rot() { # name serial signer-seed [extra args]
  local n=$1 s=$2 k=$3; shift 3
  python3 -I tools/make-update.py build "$WORK/rot-$n" 0.9.2 $s stable --key "$k" "$@" && cp "$WORK/rot-$n/manifest.txt" "$REL/manifest-rot$n.txt"
}
rot 1 20 "$WORK/vendor.seed" --trust "$(cat $WORK/b.pub)"
rot 2 21 "$WORK/b.seed" --revoke "$(cat $WORK/vendor.pub)"
rot 3 22 "$WORK/vendor.seed"
rot 4 22 "$WORK/b.seed" --revoke "$(cat $WORK/b.pub)"
rot 5 22 "$WORK/b.seed" --trust "$(cat $WORK/vendor.pub)"
rot 6 22 "$WORK/b.seed" --trust "$(cat $WORK/c.pub)" --revoke "$(cat $WORK/b.pub)"
rot 7 23 "$WORK/b.seed"
rot 8 23 "$WORK/c.seed"
print -n x > "$WORK/marker"
print "server=http://10.0.2.2:18083\nauto=off" > "$WORK/update.cfg"
mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/UPDATE.TEST
mcopy -i "$IMG@@$OFFSET" "$WORK/update.cfg" ::/ETC/UPDATE.CFG
mcopy -i "$IMG@@$OFFSET" "$WORK/vendor.pub" ::/ETC/UPDATE.KEY
python3 -I -m http.server 18083 --bind 127.0.0.1 --directory "$REL" > "$SRVLOG" 2>&1 &
SERVER=$!
sleep 1
( CALDERA_FS_IMAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 150); do grep -aq "locking stress test passed" "$LOG" && break; sleep 2; done
sleep 3
tr -d '\r' < "$LOG" | grep -a "^update:\|^  \|init: update\|FAILED" | cut -c1-120 || true
grep -aq "init: update ok" "$LOG" || { cp "$LOG" /tmp/update-fail.log; print -u2 "FAIL: the guest did not complete the update scenario (log copied to /tmp/update-fail.log)"; exit 1; }
grep -aq "FAILED" "$LOG" && { print -u2 "FAIL: init reported failures"; exit 1; }
grep -aq "does not match the manifest (size or SHA-256); nothing was changed" "$LOG" || { print -u2 "FAIL: a wrong digest was not caught at the staging step (only, at best, by the final check)"; exit 1; }
grep -aq "manifest signature verified" "$LOG" || { print -u2 "FAIL: the client never verified a signature"; exit 1; }
grep -aq "signature does not verify" "$LOG" || { print -u2 "FAIL: a manifest signed with the wrong key was not rejected for its signature"; exit 1; }
grep -aq "manifest is not signed" "$LOG" || { print -u2 "FAIL: an unsigned manifest was not rejected for being unsigned"; exit 1; }
grep -aq "trusted keys changed: 2 trusted, 0 revoked" "$LOG" || { print -u2 "FAIL: the rotation (trust B) was not applied"; exit 1; }
grep -aq "this would leave no trusted key" "$LOG" || { print -u2 "FAIL: a lock-out was not refused for the right reason"; exit 1; }
grep -aq "a revoked key cannot be trusted again" "$LOG" || { print -u2 "FAIL: re-trusting a revoked key was not refused for the right reason"; exit 1; }
grep -q "GET /files/ETC/TEST.SH" "$SRVLOG" || { print -u2 "FAIL: the server never saw the file download"; exit 1; }
print "update end-to-end test passed (signed manifest verified, wrong-key and unsigned manifests refused, check, apply, rollback, bad digest rejected, automatic mode)"
