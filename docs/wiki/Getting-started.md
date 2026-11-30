# Getting started
Needs an Apple Silicon Mac with LLVM, QEMU and mtools (`brew install llvm qemu mtools`).
```
zsh tools/build-arm64.sh      # kernel, loader, user programs, disk image
zsh tools/run-qemu-arm64.sh   # boots; the console shows the test results
```
The boot test prints `CALDERA ARM64: … test passed` lines; a healthy boot shows 17 and no `FAILED`.
