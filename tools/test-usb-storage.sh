#!/bin/zsh
# USB mass storage in QEMU: a FAT32 stick attached to the xHCI controller (usb-storage, bulk-only transport). The kernel reads a small file, reads a 300 KB file
# through many multi-sector transfers (its SHA-256 must equal the host's), and writes two files (a small one and 70,000 bytes of a known pattern) that the host then
# reads back from the image with mtools and compares. Needs mtools.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-usbs.XXXXXX")"
IMG="$WORK/stick.img"; LOG="$WORK/boot.log"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$ROOT_DIR/build/usb-storage.log" 2>/dev/null; rm -rf "$WORK"' EXIT
dd if=/dev/zero of="$IMG" bs=1m count=64 2>/dev/null
mformat -i "$IMG" -F -c 1 -T 131072 -v STICK :: > /dev/null
print "hello from a USB stick" > "$WORK/USB.TXT"; head -c 300000 /dev/urandom > "$WORK/BIG.BIN"
mcopy -i "$IMG" "$WORK/USB.TXT" ::/USB.TXT; mcopy -i "$IMG" "$WORK/BIG.BIN" ::/BIG.BIN
( CALDERA_NO_INPUT=1 CALDERA_USB_STORAGE="$IMG" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 150); do grep -aq "USB storage: wrote /CALDERA.TXT\|USB storage: writing /CALDERA.TXT failed\|no FAT file system" "$LOG" && break; sleep 2; done
sleep 3; mon="$WORK/mon"; pkill -f qemu-system-aarch64 2>/dev/null || true; sleep 2
rc=0
grep -aq "USB: mass storage device ready" "$LOG" && print "ok:   the controller enumerated the stick and READ CAPACITY answered" || { print "FAIL: no mass storage device"; rc=1; }
grep -aq "USB storage: sectors 131072" "$LOG" && print "ok:   the capacity is 131072 sectors (64 MiB), as made" || { print "FAIL: wrong capacity"; rc=1; }
grep -aq "/USB.TXT says: hello from a USB stick" "$LOG" && print "ok:   the kernel mounted the FAT32 stick and read /USB.TXT" || { print "FAIL: could not read /USB.TXT"; rc=1; }
want=$(shasum -a 256 "$WORK/BIG.BIN" | cut -d' ' -f1); got=$(tr -d '\r' < "$LOG" | grep -a "/BIG.BIN sha256" | sed 's/.*sha256 //')
[[ "$want" == "$got" ]] && print "ok:   the kernel's SHA-256 of the 300 KB file (many 32 KiB transfers) equals the host's" || { print "FAIL: BIG.BIN sha256: kernel '$got' host '$want'"; rc=1; }
mtype -i "$IMG" ::/CALDERA.TXT 2>/dev/null | grep -q "written by the Caldera kernel through USB mass storage" && print "ok:   the file the kernel wrote is on the stick (read back by mtools)" || { print "FAIL: CALDERA.TXT missing or wrong"; rc=1; }
python3 - "$IMG" <<'PY' || rc=1
import subprocess, sys
data = subprocess.run(["mcopy", "-i", sys.argv[1], "::/OUT.BIN", "-"], capture_output=True).stdout
want = bytes((k * 13 + (k >> 8) * 7 + 5) & 255 for k in range(70000))
print("ok:   the 70,000-byte file the kernel wrote is byte-identical on the stick" if data == want else "FAIL: OUT.BIN differs (%d bytes)" % len(data)); sys.exit(0 if data == want else 1)
PY
mdir -i "$IMG" :: > /dev/null 2>&1 && print "ok:   the file system is still readable by mtools after the kernel's writes" || { print "FAIL: image damaged"; rc=1; }
[[ $rc == 0 ]] && print "USB mass storage test passed" || print "USB mass storage test FAILED"
exit $rc
