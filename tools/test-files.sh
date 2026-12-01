#!/bin/zsh
# The desktop file manager in QEMU: /BIN/FILES.ELF (started when /ETC/FILES.ON exists) browses the real FAT volume. Mouse and keyboard events injected through QMP select, open, scroll,
# rename, create and delete; the program logs every step, a screendump is checked, and after QEMU stops mtools reads the disk image to confirm what was really changed.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/files"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-files.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; OFFSET=1048576
cp build/arm64/virtio-fs.img "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$OUT/boot.log" 2>/dev/null; rm -rf "$WORK"' EXIT
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/FILES.ON
mmd -i "$IMG@@$OFFSET" ::/PLAY
for n in $(seq -w 0 29); do print "file $n" > "$WORK/f$n.txt"; mcopy -i "$IMG@@$OFFSET" "$WORK/f$n.txt" "::/PLAY/f$n.txt"; done
mmd -i "$IMG@@$OFFSET" ::/PLAY/KEEP; print -n k > "$WORK/k.txt"; mcopy -i "$IMG@@$OFFSET" "$WORK/k.txt" ::/PLAY/KEEP/K.TXT
( CALDERA_FS_PERSIST=1 CALDERA_MONITOR="$WORK/mon" CALDERA_FS_IMAGE="$IMG" CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-files.py "$LOG" "$QMP" "$OUT"; rc=$?
python3 -I tools/qemu_quit.py "$WORK/mon"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2
print -- "-- the disk image after the session (read with mtools):"
LS="$(mdir -b -i "$IMG@@$OFFSET" ::/PLAY 2>&1)"; print -- "$LS" | grep -iv "f[0-9][0-9]" | head -6
if print -- "$LS" | grep -q "RENAMED.TXT\|renamed.txt"; then print -- "ok:   the renamed file is on the disk"; else print -- "FAIL: the renamed file is not on the disk"; rc=1; fi
if print -- "$LS" | grep -qi "/sub/\?$"; then print -- "FAIL: the deleted folder is still on the disk"; rc=1; else print -- "ok:   the folder that was created and deleted is gone"; fi
if print -- "$LS" | grep -qi "/KEEP/\?$"; then print -- "ok:   the non-empty folder survived the refused delete"; else print -- "FAIL: the non-empty folder is gone"; rc=1; fi
if [[ "$(mtype -i "$IMG@@$OFFSET" ::/PLAY/renamed.txt 2>/dev/null | tr -d "\r\n")" == "file 02" ]]; then print -- "ok:   the renamed file kept its contents (it was f02.txt)"; else print -- "FAIL: the renamed file lost its contents"; rc=1; fi
exit $rc
