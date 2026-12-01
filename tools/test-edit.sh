#!/bin/zsh
# The desktop text editor in QEMU: /BIN/EDIT.ELF (started when /ETC/EDIT.ON exists) edits /NOTES.TXT. Keys, mouse clicks and the wheel are injected through QMP; the editor logs what it does,
# a screendump is checked, and after QEMU stops mtools reads the disk image: the saved file must equal what the independent reference model (tools/gen_edit_vectors.py) says the same
# keystrokes produce.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/edit"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-edit.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; OFFSET=1048576
cp build/arm64/virtio-fs.img "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$OUT/boot.log" 2>/dev/null; rm -rf "$WORK"' EXIT
python3 -I tools/test-edit.py initial "$WORK/NOTES.TXT"
mcopy -i "$IMG@@$OFFSET" "$WORK/NOTES.TXT" ::/NOTES.TXT
print -n x > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/EDIT.ON
( CALDERA_FS_PERSIST=1 CALDERA_MONITOR="$WORK/mon" CALDERA_FS_IMAGE="$IMG" CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-edit.py run "$LOG" "$QMP" "$OUT" "$WORK/NOTES.TXT"; rc=$?
python3 -I tools/qemu_quit.py "$WORK/mon"; sleep 1; pkill -f qemu-system-aarch64 2>/dev/null; sleep 2
mtype -i "$IMG@@$OFFSET" ::/NOTES.TXT > "$WORK/saved.txt" 2>/dev/null
python3 -I tools/test-edit.py verify "$WORK/saved.txt" "$OUT/expected.txt" || rc=1
exit $rc
