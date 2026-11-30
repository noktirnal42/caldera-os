#!/bin/zsh
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
IMAGE="${1:-build/arm64/caldera-uefi.img}"
FIRMWARE="${QEMU_SHARE:-/opt/homebrew/opt/qemu/share/qemu}"
test -f "$IMAGE"
exec qemu-system-aarch64 -machine virt,gic-version=2 -cpu cortex-a72 -m 512M \
  -drive if=pflash,format=raw,readonly=on,file="$FIRMWARE/edk2-aarch64-code.fd" \
  -drive format=raw,file="$IMAGE",if=none,id=esp,snapshot=on \
  -device virtio-blk-pci,drive=esp -device ramfb \
  -serial stdio -monitor none -display "${CALDERA_DISPLAY:-none}"
