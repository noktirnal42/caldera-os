#!/bin/zsh
# FAT32 driver tests with mtools as an independent oracle: mtools builds the images the driver reads, and extracts the
# files the driver wrote. Skipped if mtools is not installed.
set -euo pipefail
ROOT_DIR="${0:A:h}/.."
cd "$ROOT_DIR"
if ! command -v mformat >/dev/null || ! command -v mtype >/dev/null; then print "FAT32 tests skipped (mtools not installed)"; exit 0; fi
mkdir -p build/tests
clang -std=c11 -Wall -Wextra -Werror -g tests/fat_test.c kernel/fat.c kernel/blockdev.c -o build/tests/fat_test
WORK="$(mktemp -d "${TMPDIR:-/tmp}/caldera-fat.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
for spc in 1 8; do
  mkdir -p "$WORK/$spc"
  python3 -I tests/fat_fixture.py make "$WORK/$spc" "$spc"
  build/tests/fat_test "$WORK/$spc/fat.img" "$WORK/$spc/manifest.txt" $([[ $spc == 1 ]] && print full || print x)
  python3 -I tests/fat_fixture.py verify "$WORK/$spc"
done
print "FAT32 driver tests passed (read and write cross-checked against mtools, 512 B and 4 KiB clusters)"
