#!/bin/zsh
# The installer engine on the host: the two unit tests (ASan/UBSan), then an independent check of the finished disk with Python (GPT and FAT32 structure from the raw bytes) and mtools (every file read back
# through a different FAT implementation and compared with the source volumes, including modification times). Part of the host suite (tools/test-arm64-memory.sh).
set -euo pipefail
cd "${0:A:h}/.."
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -g -O1"
mkdir -p build/tests build/inst
clang -std=c11 -Wall -Wextra -Werror ${=SAN} tests/install_test.c kernel/gptw.c kernel/fatfmt.c kernel/gpt.c kernel/fat.c kernel/blockdev.c -o build/tests/install_test
build/tests/install_test build/install.img
python3 -I tools/verify_disk.py gpt build/install.img 2048:83967:C12A7328-F81F-11D2-BA4B-00A0C93EC93B:"CALDERA ESP" 83968:165887:EBD0A0A2-B9E5-4433-87C0-68B6B72699C7:"Caldera system" > /dev/null
python3 -I tools/verify_disk.py fat32 build/install.img 1048576 41943040 "CALDERA ESP" > /dev/null; python3 -I tools/verify_disk.py fat32 build/install.img 42991616 41943040 CALDERAFS > /dev/null
python3 -I tools/verify_disk.py fat32 build/install_fresh.img 1048576 41943040 "CALDERA ESP" --fresh > /dev/null; python3 -I tools/verify_disk.py fat32 build/install_fresh.img 42991616 41943040 CALDERAFS --fresh > /dev/null
mcopy -i build/install.img@@1048576 ::/EFI/CALDERA/KERNEL.BIN build/inst/k.out; cmp build/inst/k.out build/install_kernel.bin
print "installer core: the independent checker and mtools agree with the kernel's GPT writer and FAT32 formatter (disk filled with old data beforehand, fresh volumes checked exactly)"
clang -std=c11 -Wall -Wextra -Werror ${=SAN} tests/install2_test.c kernel/install.c kernel/gptw.c kernel/fatfmt.c kernel/gpt.c kernel/fat.c kernel/blockdev.c -o build/tests/install2_test
build/tests/install2_test build/inst | tee build/inst/out.txt | head -3
read _ EF EL SF SL < <(grep '^layout' build/inst/out.txt)
python3 -I tools/verify_disk.py gpt build/inst/installed.img "$EF:$EL:C12A7328-F81F-11D2-BA4B-00A0C93EC93B:CALDERA ESP" "$SF:$SL:EBD0A0A2-B9E5-4433-87C0-68B6B72699C7:Caldera system" | tail -2
python3 -I tools/verify_disk.py fat32 build/inst/installed.img $((EF * 512)) $(((EL - EF + 1) * 512)) "CALDERA ESP" | tail -1
python3 -I tools/verify_disk.py fat32 build/inst/installed.img $((SF * 512)) $(((SL - SF + 1) * 512)) CALDERAFS | tail -1
rm -rf build/inst/t; mkdir -p build/inst/t/src-esp build/inst/t/dst-esp build/inst/t/src-sys build/inst/t/dst-sys
mcopy -s -m -i build/inst/src-esp.img :: build/inst/t/src-esp/ ; mcopy -s -m -i build/inst/installed.img@@$((EF * 512)) :: build/inst/t/dst-esp/
mcopy -s -m -i build/inst/src-sys.img :: build/inst/t/src-sys/ ; mcopy -s -m -i build/inst/installed.img@@$((SF * 512)) :: build/inst/t/dst-sys/
print -n "ESP volume:    "; python3 -I tools/compare_trees.py build/inst/t/src-esp build/inst/t/dst-esp
print -n "system volume: "; python3 -I tools/compare_trees.py build/inst/t/src-sys build/inst/t/dst-sys
print "installer host test passed"
