#!/usr/bin/env python3
"""Host-only: create the two raw disks the kernel's virtio-blk test expects.
build/arm64/virtio-rw.img  (1 MiB, 2048 sectors): every byte is a function of its absolute sector and offset.
build/arm64/virtio-ro.img  (128 KiB): same pattern, but sector 0 starts with a marker; attached read-only.
Refuses to overwrite existing files."""
import os, sys

def sector(n):
    return bytes((((n * 131 + j * 7 + (j >> 5)) ^ 0x5A) & 0xFF) for j in range(512))

def make(path, sectors, marker=None):
    if os.path.exists(path):
        return
    with open(path, "xb") as f:
        for n in range(sectors):
            s = sector(n)
            if n == 0 and marker:
                s = marker + s[len(marker):]
            f.write(s)

out = sys.argv[1] if len(sys.argv) > 1 else "build/arm64"
os.makedirs(out, exist_ok=True)
make(os.path.join(out, "virtio-rw.img"), 2048)
make(os.path.join(out, "virtio-ro.img"), 256, b"CALDERA-RO-DISK\0")
