#!/usr/bin/env python3
"""Check the PNG files written by tests/pngw_test.c with Pillow and zlib (independent decoders): the pixels must equal the raw RGB the test pushed in, and every chunk CRC must be right.
usage: verify_png.py DIR MANIFEST   (manifest lines: "tN WIDTH HEIGHT")"""
import sys, struct, zlib
from PIL import Image
d, manifest = sys.argv[1], sys.argv[2]
bad = n = 0
for line in open(manifest):
    parts = line.split()
    if len(parts) != 3 or not parts[0].startswith("t"): continue
    name, w, h = parts[0], int(parts[1]), int(parts[2]); png = open(f"{d}/{name}.png", "rb").read(); raw = open(f"{d}/{name}.raw", "rb").read()
    pos = 8; idat = b""; chunks = []
    if png[:8] != b"\x89PNG\r\n\x1a\n": print("BAD SIGNATURE", name); bad += 1; continue
    while pos < len(png):
        ln, typ = struct.unpack(">I4s", png[pos:pos + 8]); body = png[pos + 8:pos + 8 + ln]; crc = struct.unpack(">I", png[pos + 8 + ln:pos + 12 + ln])[0]
        if zlib.crc32(typ + body) != crc: print("BAD CRC", name, typ); bad += 1
        chunks.append(typ); idat += body if typ == b"IDAT" else b""; pos += 12 + ln
    if chunks[0] != b"IHDR" or chunks[-1] != b"IEND" or chunks.count(b"IHDR") != 1 or chunks.count(b"IEND") != 1: print("BAD CHUNK ORDER", name, chunks[:3]); bad += 1
    try: data = zlib.decompress(idat)
    except zlib.error as e: print("BAD ZLIB", name, e); bad += 1; continue
    if len(data) != h * (1 + 3 * w) or any(data[y * (1 + 3 * w)] != 0 for y in range(h)): print("BAD RAW SIZE/FILTER", name); bad += 1; continue
    im = Image.open(f"{d}/{name}.png"); im.load()
    if im.mode != "RGB" or im.size != (w, h) or im.tobytes() != raw: print("PIXEL MISMATCH", name, im.mode, im.size); bad += 1
    n += 1
if n == 0: bad += 1; print("no files were checked")
print(f"png writer: {n} files decoded by Pillow and zlib, {'FAILED' if bad else 'all pixels and checksums match'}")
sys.exit(1 if bad else 0)
