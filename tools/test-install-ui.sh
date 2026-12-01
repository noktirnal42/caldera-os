#!/bin/zsh
# The installer program in QEMU, used the way a person would: /BIN/INSTALL.ELF (started by /ETC/INSTALL.ON) lists the blank disks, keys and clicks are injected through QMP, and screenshots are taken of each screen.
# Two boots on the same blank 128 MiB disk (the test disks, the system disk and the ESP are never offered because they are not blank): 1. the person goes as far as the confirmation, tries Enter without the word and
# then backs out with Esc: the disk must still be all zeros; 2. the person types ERASE, the kernel installs while the program shows its progress, and the finished disk is verified from the host (Python and
# mtools, as in tools/test-install.sh). Then the installed disk is booted on its own (tools/test-install-boot.sh).
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/install-ui"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-iui.XXXXXX")"; trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
OFFSET=1048576; rc=0
ok() { print -- "ok:   $1"; }
bad() { print -- "FAIL: $1"; rc=1; }
zsh tools/package-arm64.sh "$WORK/esp.img" > /dev/null
cp build/arm64/virtio-fs.img "$WORK/sys.img"; print -n x > "$WORK/marker"; mcopy -o -i "$WORK/sys.img@@$OFFSET" "$WORK/marker" ::/ETC/INSTALL.ON
TARGET="$WORK/target.img"; truncate -s 128m "$TARGET"
boot() { # label mode
  local log="$WORK/$1.log" qmp="$WORK/$1.qmp" mon="$WORK/$1.mon"
  ( CALDERA_QMP="$qmp" CALDERA_MONITOR="$mon" CALDERA_ESP_IMAGE="$WORK/esp.img" CALDERA_FS_IMAGE="$WORK/sys.img" CALDERA_INSTALL_TARGET="$TARGET" zsh tools/run-qemu-arm64.sh > "$log" 2>&1 & )
  for i in $(seq 1 60); do [[ -S "$qmp" ]] && break; sleep 1; done
  python3 -I tools/test-install-ui.py "$2" "$log" "$qmp" "$OUT" || rc=1
  python3 -I tools/qemu_quit.py "$mon"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2; cp "$log" "$OUT/$1.log"
}
print -- "-- 1. looking, trying, backing out"
boot cancel cancel
if [[ "$(python3 -c "import sys;d=open('$TARGET','rb').read();print(1 if not any(d) else 0)")" == 1 ]]; then ok "the disk is still all zeros after the person backed out (nothing was written)"; else bad "the disk was modified by the cancelled attempt"; fi
print -- "-- 2. installing"
boot install install
P1=$((2048 * 512)); P2=$((83968 * 512))
if python3 -I tools/verify_disk.py gpt "$TARGET" "2048:83967:C12A7328-F81F-11D2-BA4B-00A0C93EC93B:CALDERA ESP" "83968:260095:EBD0A0A2-B9E5-4433-87C0-68B6B72699C7:Caldera system" > "$WORK/v1.txt" 2>&1; then ok "GPT written by the kernel: both partitions, CRC-32s, backup (independent checker)"; else bad "GPT: $(tail -1 "$WORK/v1.txt")"; fi
python3 -I tools/verify_disk.py fat32 "$TARGET" $P1 $((81920 * 512)) "CALDERA ESP" > /dev/null 2>&1 && ok "EFI System Partition is valid FAT32" || bad "ESP FAT32 check failed"
python3 -I tools/verify_disk.py fat32 "$TARGET" $P2 $(((260095 - 83968 + 1) * 512)) CALDERAFS > /dev/null 2>&1 && ok "system partition is valid FAT32" || bad "system FAT32 check failed"
mkdir -p "$WORK/t/ss" "$WORK/t/ds"; mcopy -s -m -i "$WORK/sys.img@@$OFFSET" :: "$WORK/t/ss/" 2>/dev/null; mcopy -s -m -i "$TARGET@@$P2" :: "$WORK/t/ds/" 2>/dev/null
if R="$(python3 -I tools/compare_trees.py "$WORK/t/ss" "$WORK/t/ds" --only-src big.bin --only-src ETC/INSTALL.ON --only-dst KERNEL.TXT --only-dst ETC/SETUP.ON --ignore-contents HELLO.TXT)"; then ok "system copy (without the /ETC/INSTALL.ON marker, deliberately): ${R#ok:   }"; else bad "system copy differs: $R"; fi
cp "$TARGET" "$ROOT_DIR/build/install-disk-ui.img"
print -- "-- 3. the installed disk boots on its own"
zsh tools/test-install-boot.sh build/install-disk-ui.img 2>&1 | grep -a "ok:\|FAIL\|passed\|FAILED" | sed 's/^/      /'; [[ ${pipestatus[1]} == 0 ]] || rc=1
[[ $rc == 0 ]] && print "installer UI test passed" || print "installer UI test FAILED"
exit $rc
