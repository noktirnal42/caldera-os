#!/bin/zsh
# End to end against the REAL published GitHub Release (needs internet): a guest whose /BIN/HTTPD.ELF was replaced pulls
# https://github.com/noktirnal42/caldera-os/releases/latest/download over TLS 1.3 (following GitHub's redirect to its asset host), verifies the
# manifest signature with the release public key from docs/RELEASES.md, repairs HTTPD.ELF byte-exactly, and stages the release kernel on the ESP.
# Needs a built tree (the programs must equal the release's: build with CALDERA_BUILD_TAG=v0.1.0 or compare after) and mtools.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/arm64"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-ghrel.XXXXXX")"
IMG="$WORK/fs.img"; ESP="$WORK/esp.img"; LOG="$WORK/boot.log"; OFFSET=1048576
trap 'cp "$LOG" "$ROOT_DIR/build/ghrel.log" 2>/dev/null; pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
rc=0
PUB="$(grep -Eo '^[0-9a-f]{64}$' docs/RELEASES.md | head -1)"
[[ -n "$PUB" ]] || { print "FAIL: no release public key found in docs/RELEASES.md"; exit 1; }
cp "$OUT/virtio-fs.img" "$IMG"; zsh tools/package-arm64.sh "$ESP" > /dev/null
python3 -I tools/make-trust.py "$WORK/trust.bin" "$(python3 -c 'import certifi;print(certifi.where())')" 2>/dev/null | tail -1
print "$PUB" > "$WORK/update.key"
print "server=https://github.com/noktirnal42/caldera-os/releases/latest/download\nlayout=flat\nauto=off" > "$WORK/update.cfg"
print -n x > "$WORK/marker"
mcopy -o -i "$IMG@@$OFFSET" "$OUT/user/hello.elf" ::/BIN/HTTPD.ELF               # damage a program: the update must restore it
mcopy -o -i "$IMG@@$OFFSET" "$WORK/trust.bin" ::/ETC/TRUST.BIN
mcopy -o -i "$IMG@@$OFFSET" "$WORK/update.key" ::/ETC/UPDATE.KEY
mcopy -o -i "$IMG@@$OFFSET" "$WORK/update.cfg" ::/ETC/UPDATE.CFG
mcopy -o -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/KUPDATE.ON
( CALDERA_MONITOR="$WORK/mon" CALDERA_ESP_IMAGE="$ESP" CALDERA_FS_IMAGE="$IMG" CALDERA_FS_PERSIST=1 zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 300); do grep -aq "init: processes, pipes, files, directories and the utilities all ok\|check(s) FAILED" "$LOG" && break; sleep 2; done
sleep 3; python3 -I tools/qemu_quit.py "$WORK/mon"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null || true; sleep 1
tr -d '\r' < "$LOG" | grep -a "^update:\|^  \|^fetch:\|init: kernel update\|FAILED" | cut -c1-150 | head -20
grep -aq "manifest signature verified" "$LOG" && print "ok:   the manifest signature verified against the release key" || { print "FAIL: no signature verification"; rc=1; }
grep -aq "downloaded and verified /BIN/HTTPD.ELF" "$LOG" && print "ok:   HTTPD.ELF was downloaded and verified" || { print "FAIL: HTTPD.ELF was not fetched"; rc=1; }
grep -aq "kernel staged in slot B" "$LOG" && print "ok:   the release kernel was staged in slot B" || { print "FAIL: kernel not staged"; rc=1; }
mcopy -i "$IMG@@$OFFSET" ::/BIN/HTTPD.ELF "$WORK/httpd.back" 2>/dev/null; curl -sL https://github.com/noktirnal42/caldera-os/releases/latest/download/BIN-HTTPD.ELF -o "$WORK/httpd.asset"; cmp -s "$WORK/httpd.back" "$WORK/httpd.asset" && print "ok:   /BIN/HTTPD.ELF is byte-identical to the release asset downloaded independently with curl" || { print "FAIL: HTTPD.ELF differs"; rc=1; }
mcopy -i "$ESP" ::/EFI/CALDERA/KERNELB.BIN "$WORK/kb.bin" 2>/dev/null; curl -sL https://github.com/noktirnal42/caldera-os/releases/latest/download/KERNEL.BIN -o "$WORK/kernel.asset"; cmp -s "$WORK/kb.bin" "$WORK/kernel.asset" && print "ok:   KERNELB.BIN on the ESP is byte-identical to the release KERNEL.BIN downloaded with curl" || { print "FAIL: KERNELB.BIN differs from the release kernel"; rc=1; }
mtype -i "$ESP" ::/EFI/CALDERA/BOOT.CFG 2>/dev/null | tr -d '\r' | grep -aq "trial B" && print "ok:   BOOT.CFG has slot B on trial" || { print "FAIL: BOOT.CFG has no trial B"; rc=1; }
[[ $rc == 0 ]] && print "GitHub release pull test passed" || print "GitHub release pull test FAILED"
exit $rc
