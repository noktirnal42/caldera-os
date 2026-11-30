#!/bin/zsh
set -euo pipefail

ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"

QEMU="${QEMU:-qemu-system-x86_64}"
QEMU_SHARE="${QEMU_SHARE:-/opt/homebrew/opt/qemu/share/qemu}"

if [[ ! -f build/esp/EFI/BOOT/BOOTX64.EFI ]]; then
    echo "Build artifacts are missing; run tools/build.sh first." >&2
    exit 1
fi

exec "$QEMU" \
    -machine q35 \
    -m 256M \
    -nodefaults \
    -vga std \
    -serial stdio \
    -monitor none \
    -drive if=pflash,format=raw,readonly=on,file="$QEMU_SHARE/edk2-x86_64-code.fd" \
    -drive format=raw,file=fat:rw:"$ROOT_DIR/build/esp" \
    -display "${CALDERA_DISPLAY:-none}"
