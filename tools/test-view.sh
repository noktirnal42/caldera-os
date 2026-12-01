#!/bin/zsh
# The image viewer in QEMU: /BIN/VIEW.ELF (started when /ETC/VIEW.ON exists; the file's text is the image to open) shows PNG files from /IMG, decoded in the guest (inflate and PNG code written for Caldera). Pillow
# makes the images (RGB, RGBA with alpha, 4-bit palette, a large 1600x1100 image that must be shrunk by 3, and a truncated file); the right arrow steps through them; after each, the window's pixels in a QEMU
# screendump are compared with what an independent computation says they should be.
set -uo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="$ROOT_DIR/build/view"; rm -rf "$OUT"; mkdir -p "$OUT"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-view.XXXXXX")"
IMG="$WORK/fs.img"; LOG="$WORK/boot.log"; QMP="$WORK/qmp.sock"; OFFSET=1048576
cp build/arm64/virtio-fs.img "$IMG"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; cp "$LOG" "$OUT/boot.log" 2>/dev/null; rm -rf "$WORK"' EXIT
python3 -I tools/test-view.py make "$OUT"
mmd -i "$IMG@@$OFFSET" ::/IMG
for f in A B C D E; do mcopy -i "$IMG@@$OFFSET" "$OUT/$f.PNG" "::/IMG/$f.PNG"; done
print -n "/IMG/A.PNG" > "$WORK/marker"; mcopy -i "$IMG@@$OFFSET" "$WORK/marker" ::/ETC/VIEW.ON
( CALDERA_FS_IMAGE="$IMG" CALDERA_QMP="$QMP" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 60); do [[ -S "$QMP" ]] && break; sleep 1; done
python3 -I tools/test-view.py run "$LOG" "$QMP" "$OUT"
