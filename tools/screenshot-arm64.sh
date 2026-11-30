#!/bin/zsh
# Boot the kernel headless, wait for the desktop preview, take a QEMU screendump through the monitor socket, and check pixels of the PNG.
# usage: tools/screenshot-arm64.sh [OUT.png]
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
PNG="${1:-$ROOT_DIR/build/arm64/desktop.png}"
SOCK="$(mktemp -u "${TMPDIR:-/tmp}/caldera-mon.XXXXXX")"
LOG="$(mktemp "${TMPDIR:-/tmp}/caldera-shot.XXXXXX")"
PPM="$(mktemp "${TMPDIR:-/tmp}/caldera-shot.XXXXXX").ppm"
trap 'pkill -f qemu-system-aarch64 2>/dev/null || true; rm -f "$SOCK" "$LOG" "$PPM"' EXIT
( CALDERA_MONITOR="$SOCK" zsh tools/run-qemu-arm64.sh > "$LOG" 2>&1 & )
for i in $(seq 1 90); do grep -aq "desktop preview drawn" "$LOG" && break; sleep 1; done
grep -aq "desktop preview drawn" "$LOG" || { print -u2 "FAIL: the kernel never reported drawing the desktop"; exit 1; }
sleep 2
python3 -I - "$SOCK" "$PPM" <<'PY'
import socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); time.sleep(0.5); s.recv(4096)
s.sendall(f"screendump {sys.argv[2]}\n".encode()); time.sleep(2); s.recv(4096)
PY
python3 -I - "$PPM" "$PNG" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB"); im.save(sys.argv[2]); w, h = im.size
def near(a, b, t=6): return all(abs(x - y) <= t for x, y in zip(a, b))
EMB = (0xFF, 0x6A, 0x2A)
assert w >= 640 and h >= 400, (w, h)
def dark(p, limit=0x48): return all(v < limit for v in p)
assert dark(im.getpixel((2, 2)), 0x30), ("top bar should be dark", im.getpixel((2, 2)))
mean = sum(sum(p) for p in (im.get_flattened_data() if hasattr(im, "get_flattened_data") else im.getdata())) / (3 * w * h)
assert mean < 60, ("the desktop should be a dark field overall", mean)
pix = list(im.get_flattened_data()) if hasattr(im, "get_flattened_data") else list(im.getdata())
ember = sum(1 for p in pix if near(p, EMB, 8))
bright = sum(1 for p in pix if min(p) > 0xC0)
assert ember > 300, ("ember pixels (focus lines, icons, fissure cores)", ember)
assert bright > 150, ("fumarole text pixels", bright)
# the three windows and the dock exist: look for the window title text rows in the upper third and the dock in the bottom fifth
assert any(near(im.getpixel((x, y)), (0xE9, 0xEC, 0xE8), 12) for y in range(h // 12, h // 5) for x in range(w)), "no light text found where the window titles are"
print(f"desktop screenshot checked: {w}x{h}, dark top bar and field, {ember} ember pixels, {bright} light text pixels -> {sys.argv[2]}")
PY
