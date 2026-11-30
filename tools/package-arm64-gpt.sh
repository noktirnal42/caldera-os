#!/bin/zsh
# Build a GPT disk image with a FAT32 EFI System Partition holding the ARM64 loader and kernel.
# Host-only; requires python3 and mtools. Refuses to overwrite an existing image.
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="${1:-build/arm64/caldera-gpt.img}"
ESP="build/arm64/esp"
for tool in python3 mformat mmd mcopy; do
  command -v "$tool" >/dev/null || { print -u2 "Missing host tool: $tool"; exit 1; }
done
test -f "$ESP/EFI/BOOT/BOOTAA64.EFI"
test -f "$ESP/EFI/CALDERA/KERNEL.BIN"
read OFFSET SIZE < <(python3 -I tools/make_gpt.py "$OUT" 72)
SECTORS=$(( SIZE / 512 ))
mformat -i "$OUT@@$OFFSET" -F -T "$SECTORS" -v CALDERA ::
mmd -i "$OUT@@$OFFSET" ::/EFI ::/EFI/BOOT ::/EFI/CALDERA
mcopy -i "$OUT@@$OFFSET" "$ESP/EFI/BOOT/BOOTAA64.EFI" ::/EFI/BOOT/BOOTAA64.EFI
mcopy -i "$OUT@@$OFFSET" "$ESP/EFI/CALDERA/KERNEL.BIN" ::/EFI/CALDERA/KERNEL.BIN
print "Created GPT UEFI disk image: $OUT (ESP offset $OFFSET, $SIZE bytes)"
