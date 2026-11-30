#!/usr/bin/env python3
"""Host-only tool: create a raw GPT disk image with one EFI System Partition.

Usage: make_gpt.py IMAGE SIZE_MIB
Prints the partition byte offset and size (for `mformat -i IMAGE@@OFFSET`).
Not part of the Caldera runtime. Refuses to overwrite an existing file.
"""
import os
import struct
import sys
import uuid
import zlib

SECTOR = 512
ALIGN = 2048  # 1 MiB
ESP_TYPE = uuid.UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B")
ENTRIES, ENTRY_SIZE = 128, 128
ENTRY_SECTORS = ENTRIES * ENTRY_SIZE // SECTOR  # 32


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    path, size_mib = sys.argv[1], int(sys.argv[2])
    if size_mib < 40:
        sys.exit("size must be >= 40 MiB (FAT32 minimum)")
    if os.path.exists(path):
        sys.exit(f"Refusing to overwrite existing image: {path}")
    total = size_mib * 1024 * 1024 // SECTOR
    first = ALIGN
    last = (total - 1 - ENTRY_SECTORS - 1) // ALIGN * ALIGN - 1  # leave room for backup GPT
    disk_guid = uuid.uuid4()
    part_guid = uuid.uuid4()

    entry = bytearray(ENTRY_SIZE)
    entry[0:16] = ESP_TYPE.bytes_le
    entry[16:32] = part_guid.bytes_le
    struct.pack_into("<QQQ", entry, 32, first, last, 0)
    name = "CALDERA ESP".encode("utf-16-le")
    entry[56:56 + len(name)] = name
    entries = bytes(entry) + bytes(ENTRY_SIZE * (ENTRIES - 1))
    entries_crc = zlib.crc32(entries) & 0xFFFFFFFF

    def header(my_lba, other_lba, entries_lba):
        h = bytearray(92)
        h[0:8] = b"EFI PART"
        struct.pack_into("<IIIIQQQQ", h, 8, 0x00010000, 92, 0, 0,
                         my_lba, other_lba, 34, total - 34)
        h[56:72] = disk_guid.bytes_le
        struct.pack_into("<QIII", h, 72, entries_lba, ENTRIES, ENTRY_SIZE, entries_crc)
        struct.pack_into("<I", h, 16, zlib.crc32(bytes(h)) & 0xFFFFFFFF)
        return bytes(h).ljust(SECTOR, b"\0")

    # Protective MBR
    mbr = bytearray(SECTOR)
    mbr[446:462] = struct.pack("<BBBBBBBBII", 0, 0, 2, 0, 0xEE, 0xFF, 0xFF, 0xFF,
                               1, min(total - 1, 0xFFFFFFFF))
    mbr[510:512] = b"\x55\xAA"

    with open(path, "xb") as f:
        f.truncate(total * SECTOR)
        f.seek(0)
        f.write(mbr)
        f.write(header(1, total - 1, 2))
        f.write(entries)
        f.seek((total - 1 - ENTRY_SECTORS) * SECTOR)
        f.write(entries)
        f.write(header(total - 1, 1, total - 1 - ENTRY_SECTORS))

    print(f"{first * SECTOR} {(last - first + 1) * SECTOR}")


if __name__ == "__main__":
    main()
