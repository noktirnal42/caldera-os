#!/bin/zsh
# The installed disk boots ON ITS OWN: the disk written by the kernel's installer (tools/test-install.sh keeps it as build/install-disk.img) is the only disk of the machine (CALDERA_STANDALONE=1: no test
# disks, no separate system disk). UEFI finds its EFI System Partition and loader, the loader starts the kernel, the kernel mounts the SYSTEM PARTITION OF THE SAME DISK (found by its partition type, through
# the ESP's driver instance) and runs the desktop and programs from it: the terminal is opened by a marker file on the installed volume and commands typed into it run programs from the installed /BIN.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/install-boot"; rm -rf "$OUT"; mkdir -p "$OUT"
SRC="${1:-build/install-disk.img}"
[[ -f "$SRC" ]] || zsh tools/test-install.sh > /dev/null 2>&1
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-ib.XXXXXX")"; trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -rf "$WORK"' EXIT
IMG="$WORK/disk.img"; cp "$SRC" "$IMG"; LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; MON="$WORK/mon"
print -n x > "$WORK/marker"; mdel -i "$IMG@@$((83968 * 512))" ::/ETC/SETUP.ON 2>/dev/null          # the first-run assistant would take the keyboard focus (tools/test-setup.sh covers it)
mcopy -o -i "$IMG@@$((83968 * 512))" "$WORK/marker" ::/ETC/TERM.ON
( CALDERA_STANDALONE=1 CALDERA_ESP_IMAGE="$IMG" CALDERA_QMP="$QMP" CALDERA_MONITOR="$MON" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-install-boot.py "$LOG" "$QMP" "$OUT"; rc=$?
python3 -I tools/qemu_quit.py "$MON"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2; cp "$LOG" "$OUT/boot.log"
if python3 -I tools/verify_disk.py fat32 "$IMG" $((83968 * 512)) $(((260095 - 83968 + 1) * 512)) CALDERAFS > /dev/null 2>&1; then print "ok:   the installed system volume is still a valid FAT32 volume after the boot"; else print "FAIL: the system volume is damaged after the boot"; rc=1; fi
[[ $rc == 0 ]] && print "installed-disk boot test passed" || print "installed-disk boot test FAILED"
exit $rc
