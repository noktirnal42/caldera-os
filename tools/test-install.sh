#!/bin/zsh
# The kernel installs the running system onto a blank disk, in QEMU (the installer engine, kernel/install.c, with the virtio disk and the system's own volumes behind it). A 128 MiB blank disk marked
# "CALDERA-INSTALL-TARGET" is attached next to the system disk and the real EFI System Partition (a GPT image from tools/package-arm64.sh); the kernel partitions it (EFI System Partition + system partition),
# formats both as FAT32 and copies everything; after QEMU stops, Python checks the GPT and both FAT32 volumes from the raw bytes and mtools extracts both partitions to be compared with the volumes they were
# copied from (names, sizes, bytes, modification times). Disks that must NOT be touched are tried too: one without the marker, one with a non-blank second sector, one that is too small. A screenshot of the
# desktop shows that the system still comes up after the installation. This is groundwork: there is no installer user interface, and the installed disk is not yet booted on its own (see HANDOFF).
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/install"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-install.XXXXXX")"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
OFFSET=1048576; rc=0
ok() { print -- "ok:   $1"; }
bad() { print -- "FAIL: $1"; rc=1; }
zsh tools/package-arm64.sh "$WORK/esp.img" > /dev/null                      # the real ESP (GPT image) the system boots from
mk_target() { # name size_mib mark(1/0) dirty_sector1(1/0)
  local f="$WORK/$1.img"; rm -f "$f"; truncate -s ${2}m "$f"
  [[ $3 == 1 ]] && printf 'CALDERA-INSTALL-TARGET' | dd of="$f" bs=1 conv=notrunc 2> /dev/null
  [[ $4 == 1 ]] && printf 'not blank' | dd of="$f" bs=512 seek=1 conv=notrunc 2> /dev/null
}
boot() { # target_image log wait_for_text
  local log="$WORK/$2.log" sock="$WORK/$2.mon" qmp="$WORK/$2.qmp"
  ( CALDERA_MONITOR="$sock" CALDERA_QMP="$qmp" CALDERA_ESP_IMAGE="$WORK/esp.img" CALDERA_FS_IMAGE=build/arm64/virtio-fs.img CALDERA_INSTALL_TARGET="$1" zsh tools/run-qemu-arm64.sh > "$log" 2>&1 & )
  for i in $(seq 1 150); do grep -aq "compositor: desktop session: system disk mounted" "$log" && break; sleep 2; done
  sleep 6
  if [[ "$3" == shot ]]; then python3 -I - "$qmp" "$OUT/desktop-after-install.ppm" <<'PY'
import sys, os, time
sys.path.insert(0, "tools"); import qemu_input
q = qemu_input.Qemu(sys.argv[1]); time.sleep(1); q.screendump(sys.argv[2])
for _ in range(50):
    if os.path.exists(sys.argv[2]) and os.path.getsize(sys.argv[2]) > 1000: break
    time.sleep(0.1)
time.sleep(0.3)
from PIL import Image
Image.open(sys.argv[2]).convert("RGB").save(sys.argv[2].replace(".ppm", ".png")); os.remove(sys.argv[2])
PY
  fi
  python3 -I tools/qemu_quit.py "$sock"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2
  cp "$log" "$OUT/$2.log"
}
print -- "-- 1. a marked blank disk is installed"
mk_target good 128 1 0; boot "$WORK/good.img" good shot
L="$(tr -d '\r' < "$WORK/good.log")"
print -r -- "$L" | grep -a "installer:" | cut -c1-170 | sed 's/^/      /'
print -r -- "$L" | grep -aq "installer: target disk found, 262144 sectors" && ok "the kernel found the marked disk" || bad "the marked disk was not found"
print -r -- "$L" | grep -aq "installer: done: both volumes written and checked clean" && ok "the installer reported success" || bad "no success line"
print -r -- "$L" | grep -aq "installer: FAILED" && bad "the installer reported a failure"
print -r -- "$L" | grep -aq "compositor: desktop session: system disk mounted" && ok "the desktop session still starts after the installation" || bad "no desktop session"
if python3 -I tools/verify_disk.py gpt "$WORK/good.img" "2048:83967:C12A7328-F81F-11D2-BA4B-00A0C93EC93B:CALDERA ESP" "83968:260095:EBD0A0A2-B9E5-4433-87C0-68B6B72699C7:Caldera system" > "$WORK/v1.txt" 2>&1; then ok "GPT: protective MBR, both headers and arrays, CRC-32s, the two expected partitions"; else bad "GPT check: $(tail -1 "$WORK/v1.txt")"; fi
if python3 -I tools/verify_disk.py fat32 "$WORK/good.img" $((2048 * 512)) $((81920 * 512)) "CALDERA ESP" > "$WORK/v2.txt" 2>&1; then ok "the EFI System Partition is a valid FAT32 volume (independent checker)"; else bad "ESP FAT32 check: $(tail -1 "$WORK/v2.txt")"; fi
if python3 -I tools/verify_disk.py fat32 "$WORK/good.img" $((83968 * 512)) $(((260095 - 83968 + 1) * 512)) CALDERAFS > "$WORK/v3.txt" 2>&1; then ok "the system partition is a valid FAT32 volume (independent checker)"; else bad "system FAT32 check: $(tail -1 "$WORK/v3.txt")"; fi
mkdir -p "$WORK/t/se" "$WORK/t/de" "$WORK/t/ss" "$WORK/t/ds"
ESPOFF=$(python3 -I - "$WORK/esp.img" <<'PY'
import struct, sys
d = open(sys.argv[1], "rb").read(2048); n, = struct.unpack_from("<I", d, 512 + 80); lba, = struct.unpack_from("<Q", d, 1024 + 32)
print(lba * 512)
PY
)
mcopy -s -m -i "$WORK/esp.img@@$ESPOFF" :: "$WORK/t/se/" 2>/dev/null; mcopy -s -m -i "$WORK/good.img@@$((2048 * 512))" :: "$WORK/t/de/" 2>/dev/null
mcopy -s -m -i "build/arm64/virtio-fs.img@@$OFFSET" :: "$WORK/t/ss/" 2>/dev/null; mcopy -s -m -i "$WORK/good.img@@$((83968 * 512))" :: "$WORK/t/ds/" 2>/dev/null
if R="$(python3 -I tools/compare_trees.py "$WORK/t/se" "$WORK/t/de" --only-dst EFI/CALDERA/BOOT.CFG --only-dst EFI/CALDERA/KERNELA.BIN)"; then ok "ESP copy (plus BOOT.CFG and KERNELA.BIN, the slot layout the installer adds): ${R#ok:   }"; else bad "ESP copy differs: $R"; fi
if R="$(python3 -I tools/compare_trees.py "$WORK/t/ss" "$WORK/t/ds" --only-src big.bin --only-dst KERNEL.TXT --only-dst ETC/SETUP.ON --ignore-contents HELLO.TXT)"; then ok "system copy (the running system is what is copied, so the files its own boot tests changed on the snapshot differ from the pristine image: big.bin removed, KERNEL.TXT added, HELLO.TXT rewritten, /ETC/SETUP.ON added for the first-run assistant): ${R#ok:   }"; else bad "system copy differs: $R"; fi
cp "$WORK/good.img" "$ROOT_DIR/build/install-disk.img"          # the installed disk, for tools/test-install-boot.sh
[[ -f "$OUT/desktop-after-install.png" ]] && ok "desktop screenshot saved ($OUT/desktop-after-install.png)" || bad "no screenshot"
print -- "-- 2. disks that must not be touched"
for spec in "nomark 128 0 0" "dirty 128 1 1" "small 40 1 0"; do
  set -- ${=spec}; mk_target $1 $2 $3 $4; before="$(shasum "$WORK/$1.img" | cut -d' ' -f1)"; boot "$WORK/$1.img" $1 none
  after="$(shasum "$WORK/$1.img" | cut -d' ' -f1)"
  [[ "$before" == "$after" ]] && ok "the $1 disk ($2 MiB, marker $3, non-blank second sector $4) was left untouched" || bad "the $1 disk was modified"
  tr -d '\r' < "$WORK/$1.log" | grep -aq "installer: target disk found" && bad "the $1 disk was taken as a target"
done
[[ $rc == 0 ]] && print -- "installer test passed" || print -- "installer test FAILED"
exit $rc
