#!/bin/zsh
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
OUT="${1:-build/arm64/caldera-uefi.img}"
ESP="build/arm64/esp"
if [[ -e "$OUT" ]]; then
  print -u2 "Refusing to overwrite existing image: $OUT"
  exit 1
fi
for tool in qemu-img mformat mmd mcopy; do
  command -v "$tool" >/dev/null || { print -u2 "Missing host tool: $tool"; exit 1; }
done
test -f "$ESP/EFI/BOOT/BOOTAA64.EFI"
test -f "$ESP/EFI/CALDERA/KERNEL.BIN"
qemu-img create -f raw "$OUT" 64M
mformat -i "$OUT" -F -v CALDERA ::
mmd -i "$OUT" ::/EFI ::/EFI/BOOT ::/EFI/CALDERA
mcopy -i "$OUT" "$ESP/EFI/BOOT/BOOTAA64.EFI" ::/EFI/BOOT/BOOTAA64.EFI
mcopy -i "$OUT" "$ESP/EFI/CALDERA/KERNEL.BIN" ::/EFI/CALDERA/KERNEL.BIN
print "Created FAT32 UEFI disk image: $OUT"
