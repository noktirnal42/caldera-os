#!/bin/zsh
set -euo pipefail

ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"

LLVM_BIN="${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}"
LLD_LINK="${LLD_LINK:-/opt/homebrew/bin/lld-link}"
LD_LLD="${LD_LLD:-/opt/homebrew/bin/ld.lld}"
NASM="${NASM:-/opt/homebrew/opt/nasm/bin/nasm}"
CC="${CC:-$LLVM_BIN/clang}"
OBJCOPY="${OBJCOPY:-$LLVM_BIN/llvm-objcopy}"

BUILD_DIR="$ROOT_DIR/build"
OBJ_DIR="$BUILD_DIR/obj"
ESP_DIR="$BUILD_DIR/esp"

mkdir -p "$OBJ_DIR" "$ESP_DIR/EFI/BOOT" "$ESP_DIR/EFI/CALDERA"

echo "[1/5] Building freestanding kernel objects"
"$NASM" -f elf64 kernel/arch/x86_64/entry.asm -o "$OBJ_DIR/kernel_entry.o"
"$CC" \
    -target x86_64-unknown-none-elf \
    -ffreestanding \
    -fno-builtin \
    -fno-pic \
    -fno-stack-protector \
    -fno-asynchronous-unwind-tables \
    -mno-red-zone \
    -O2 \
    -c kernel/main.c \
    -o "$OBJ_DIR/kernel_main.o"

echo "[2/5] Linking kernel at 0x100000"
"$LD_LLD" \
    -m elf_x86_64 \
    -nostdlib \
    -T kernel/linker.ld \
    -o "$BUILD_DIR/kernel.elf" \
    "$OBJ_DIR/kernel_entry.o" \
    "$OBJ_DIR/kernel_main.o"
"$OBJCOPY" -O binary "$BUILD_DIR/kernel.elf" "$ESP_DIR/EFI/CALDERA/KERNEL.BIN"

echo "[3/5] Building UEFI loader"
"$CC" \
    -target x86_64-pc-win32-coff \
    -ffreestanding \
    -fno-builtin \
    -fno-pic \
    -fno-stack-protector \
    -fno-asynchronous-unwind-tables \
    -mno-red-zone \
    -fshort-wchar \
    -O2 \
    -I bootloader \
    -c bootloader/main.c \
    -o "$OBJ_DIR/loader.o"
for m in kernel/bootcfg kernel/crypto/sha256; do
"$CC" -target x86_64-pc-win32-coff -ffreestanding -fno-builtin -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -mno-red-zone -fshort-wchar -O2 -c $m.c -o "$OBJ_DIR/loader_$(basename $m).o"
done
"$LLD_LINK" \
    /subsystem:efi_application \
    /entry:efi_main \
    /nodefaultlib \
    /machine:x64 \
    /out:"$BUILD_DIR/BOOTX64.EFI" \
    "$OBJ_DIR/loader.o" "$OBJ_DIR/loader_bootcfg.o" "$OBJ_DIR/loader_sha256.o"
cp "$BUILD_DIR/BOOTX64.EFI" "$ESP_DIR/EFI/BOOT/BOOTX64.EFI"

echo "[4/5] Inspecting artifacts"
"$LLVM_BIN/llvm-readobj" --file-headers "$BUILD_DIR/BOOTX64.EFI" | sed -n '1,32p'
"$LLVM_BIN/llvm-readelf" -h "$BUILD_DIR/kernel.elf" | sed -n '1,24p'

echo "[5/5] Build complete"
echo "ESP directory: $ESP_DIR"
echo "UEFI loader:  $BUILD_DIR/BOOTX64.EFI"
echo "Kernel:       $BUILD_DIR/kernel.elf"
