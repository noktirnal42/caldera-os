#!/usr/bin/env python3
"""A PNG corpus for user/pngr.c from an independent encoder written here (every colour type and bit depth the decoder supports, all five row filters, row-by-row random filter choice, several IDAT
splits, ancillary chunks in between) with the expected 0xRRGGBB pixels computed from the ground-truth samples, then damaged copies that must be refused. Pillow decodes a sample of the valid files
as a cross-check of this generator itself. usage: gen_png_corpus.py OUTDIR [seed]
Manifest lines: "NAME WIDTH HEIGHT ok|err"; for ok files NAME.rgb holds width*height*3 expected bytes (blended over the background 0x0E1012)."""
import random, struct, sys, zlib, os
BG = (0x0E, 0x10, 0x12)
d = sys.argv[1]; rnd = random.Random(int(sys.argv[2]) if len(sys.argv) > 2 else 1); os.makedirs(d, exist_ok=True)
def chunk(t, data): return struct.pack(">I", len(data)) + t + data + struct.pack(">I", zlib.crc32(t + data))
def paeth(a, b, c):
    p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c
def filt(ft, cur, prev, bpp):
    out = bytearray()
    for i, x in enumerate(cur):
        a = cur[i - bpp] if i >= bpp else 0; b = prev[i]; c = prev[i - bpp] if i >= bpp else 0
        pred = [0, a, b, (a + b) // 2, paeth(a, b, c)][ft]; out.append((x - pred) & 255)
    return bytes(out)
def blend(c, a):  return tuple((ch * a + bg * (255 - a)) // 255 if a != 255 else ch for ch, bg in zip(c, BG))
CH = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
def make(ctype, depth, w, h, rnd, interlace=0):
    chans = CH[ctype]; maxv = (1 << depth) - 1; pal = [tuple(rnd.randrange(256) for _ in range(3)) for _ in range(min(256, maxv + 1))] if ctype == 3 else None
    alpha = [rnd.randrange(256) for _ in range(len(pal))] if pal and rnd.random() < 0.5 else None
    pattern = rnd.randrange(3)
    samples = [[(rnd.randrange(maxv + 1) if pattern == 0 else ((x * 7 + y * 3 + k * 40) % (maxv + 1)) if pattern == 1 else (maxv if (x // 3 + y // 3) % 2 else 0)) for x in range(w) for k in range(chans)] for y in range(h)]
    if ctype == 3: samples = [[s % len(pal) for s in r] for r in samples]
    bits = chans * depth; rowbytes = (w * bits + 7) // 8; bpp = max(1, bits // 8)
    raw = bytearray(); prev = bytes(rowbytes); expect = bytearray()
    for y in range(h):
        row = bytearray(rowbytes)                                                              # pack samples MSB first
        for i, s in enumerate(samples[y]):
            if depth == 16: row[i * 2] = s >> 8; row[i * 2 + 1] = s & 255
            elif depth == 8: row[i] = s
            else: bitpos = i * depth; row[bitpos // 8] |= s << (8 - depth - bitpos % 8)
        ft = rnd.randrange(5); raw.append(ft); raw += filt(ft, bytes(row), prev, bpp); prev = bytes(row)
        for x in range(w):
            sm = samples[y][x * chans:(x + 1) * chans]
            def to8(v): return v >> 8 if depth == 16 else (v * 255 // maxv if depth < 8 and ctype != 3 else v)
            if ctype == 3: px = blend(pal[sm[0]], alpha[sm[0]] if alpha else 255)
            elif ctype == 0: px = (to8(sm[0]),) * 3
            elif ctype == 4: px = blend((to8(sm[0]),) * 3, to8(sm[1]))
            elif ctype == 2: px = tuple(to8(v) for v in sm)
            else: px = blend(tuple(to8(v) for v in sm[:3]), to8(sm[3]))
            expect += bytes(px)
    z = zlib.compress(bytes(raw), rnd.choice([0, 1, 6, 9]))
    parts = [b"\x89PNG\r\n\x1a\n", chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ctype, 0, 0, interlace))]
    if rnd.random() < 0.5: parts.append(chunk(b"gAMA", struct.pack(">I", 45455)))
    if rnd.random() < 0.3: parts.append(chunk(b"tEXt", b"Comment\x00hello"))
    if pal:
        parts.append(chunk(b"PLTE", b"".join(bytes(c) for c in pal)))
        if alpha: parts.append(chunk(b"tRNS", bytes(alpha[:rnd.randrange(1, len(alpha) + 1)]) if False else bytes(alpha)))
    k = rnd.choice([1, 1, 2, 5]); step = max(1, len(z) // k)
    for i in range(0, len(z), step): parts.append(chunk(b"IDAT", z[i:i + step]))
    if rnd.random() < 0.3: parts.append(chunk(b"tEXt", b"After\x00idat"))
    parts.append(chunk(b"IEND", b""))
    return b"".join(parts), bytes(expect)
def damage(png, rnd):
    m = bytearray(png); k = rnd.randrange(3)
    if k == 0: m[rnd.randrange(len(m))] ^= 1 << rnd.randrange(8)
    elif k == 1: m = m[:rnd.randrange(len(m))]
    else:
        pos = 8; chunks = []
        while pos < len(png): ln = struct.unpack(">I", png[pos:pos + 4])[0]; chunks.append(png[pos:pos + 12 + ln]); pos += 12 + ln
        critical = [i for i, c in enumerate(chunks) if c[4:8] in (b"IHDR", b"PLTE", b"IDAT", b"IEND")]
        if rnd.random() < 0.5: del chunks[rnd.choice(critical)]                                                          # a critical chunk missing
        else: chunks.insert(rnd.randrange(1, len(chunks)), chunk(b"IDAT", bytes(rnd.randrange(256) for _ in range(rnd.randrange(1, 20)))))           # stray pixel data (anywhere: before, between or after the real data)
        m = bytearray(png[:8] + b"".join(chunks))
    return bytes(m)
man = []; n = 0
combos = [(0, 1), (0, 2), (0, 4), (0, 8), (0, 16), (2, 8), (2, 16), (3, 1), (3, 2), (3, 4), (3, 8), (4, 8), (4, 16), (6, 8), (6, 16)]
sizes = [(1, 1), (2, 2), (3, 5), (7, 4), (8, 8), (9, 3), (17, 11), (31, 2), (64, 40), (100, 7), (255, 3)]
for ctype, depth in combos:
    for (w, h) in sizes:
        if rnd.random() < 0.45: continue
        png, exp = make(ctype, depth, w, h, rnd); name = "c%d" % n; n += 1
        open(f"{d}/{name}.png", "wb").write(png); open(f"{d}/{name}.rgb", "wb").write(exp); man.append(f"{name} {w} {h} ok")
        for _ in range(2):
            bad = damage(png, rnd); name = "c%d" % n; n += 1; open(f"{d}/{name}.png", "wb").write(bad); man.append(f"{name} {w} {h} err")
for (ctype, depth, w, h, il, label) in [(0, 8, 8, 8, 1, "interlaced"), (2, 8, 1, 1, 0, "tiny")]:
    png, exp = make(ctype, depth, w, h, rnd, il); name = "c%d" % n; n += 1; open(f"{d}/{name}.png", "wb").write(png)
    if il: man.append(f"{name} {w} {h} unsupported")
    else: open(f"{d}/{name}.rgb", "wb").write(exp); man.append(f"{name} {w} {h} ok")
for name, data in (("c%d" % (n), b""), ("c%d" % (n + 1), b"\x89PNG\r\n\x1a\n"), ("c%d" % (n + 2), b"GIF89a" + bytes(100)), ("c%d" % (n + 3), b"\x89PNG\r\n\x1a\n" + chunk(b"IEND", b""))):
    open(f"{d}/{name}.png", "wb").write(data); man.append(f"{name} 0 0 err")
# crafted refusals: each file is valid except for one defect
def mk(w, h, depth, ctype, rows, plte=None, comp=0, filt=0, idat_rows_fix=None):
    bpp_bits = CH.get(ctype, 1) * depth; rb = (max(w, 1) * bpp_bits + 7) // 8
    raw = b"".join(bytes([rows[i][0]]) + rows[i][1] for i in range(len(rows)))
    ch = [b"\x89PNG\r\n\x1a\n", chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ctype, comp, filt, 0))]
    if plte is not None: ch.append(chunk(b"PLTE", plte))
    ch += [chunk(b"IDAT", zlib.compress(raw)), chunk(b"IEND", b"")]
    return b"".join(ch)
row8 = lambda n, f=0: (f, bytes(range(n)))
def add(name, data, st="err"):
    global n
    nm = "c%d" % n; n += 1; open(f"{d}/{nm}.png", "wb").write(data); man.append(f"{nm} 0 0 {st}")
add("wide", mk(4097, 1, 8, 0, [(0, bytes(4097))]))                                             # one pixel wider than the decoder's limit
add("zero-width", mk(0, 1, 8, 0, [(0, b"")])); add("zero-height", mk(1, 0, 8, 0, []))
add("method", mk(1, 1, 8, 0, [(0, b"\x00")], comp=1)); add("filtermethod", mk(1, 1, 8, 0, [(0, b"\x00")], filt=1))
add("depth3", mk(1, 1, 3, 0, [(0, b"\x00")])); add("depth16-palette", mk(1, 1, 16, 3, [(0, b"\x00\x00")], plte=b"\x00\x00\x00")); add("ctype5", mk(1, 1, 8, 5, [(0, b"\x00")])); add("depth4-rgb", mk(1, 1, 4, 2, [(0, b"\x00\x00")]))
add("filter5", mk(2, 2, 8, 0, [(0, b"\x01\x02"), (5, b"\x03\x04")]))                       # a row filter type that does not exist
add("index-out-of-palette", mk(4, 1, 8, 3, [(0, bytes([0, 1, 2, 9]))], plte=bytes(9)))            # sample 9 with three palette entries
add("plte-too-big", mk(1, 1, 8, 3, [(0, b"\x00")], plte=bytes(3 * 257)))
add("plte-odd", mk(1, 1, 8, 3, [(0, b"\x00")], plte=bytes(7)))
add("extra-rows", mk(2, 2, 8, 0, [(0, b"\x01\x02"), (0, b"\x03\x04"), (0, b"\x05\x06")]))      # more rows than the header says
add("missing-rows", mk(2, 3, 8, 0, [(0, b"\x01\x02"), (0, b"\x03\x04")]))                    # fewer
add("partial-row", mk(4, 2, 8, 0, [(0, b"\x01\x02\x03\x04"), (0, b"\x05\x06")]))
add("no-plte", mk(2, 1, 8, 3, [(0, b"\x00\x01")]))
add("idat-trailing-bytes", b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 2, 1, 8, 0, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(b"\x00\x01\x02") + b"JUNK") + chunk(b"IEND", b""))      # data after the end of the zlib stream
open(f"{d}/manifest.txt", "w").write("\n".join(man) + "\n")
# cross-check the generator against Pillow on the valid files it can read
from PIL import Image
checked = bad = 0
for line in man:
    name, w, h, st = line.split()
    if st != "ok": continue
    try: im = Image.open(f"{d}/{name}.png"); im.load()
    except Exception: continue
    im2 = im.convert("RGBA"); exp = open(f"{d}/{name}.rgb", "rb").read(); got = bytearray()
    for (r, g, b, a) in im2.getdata(): got += bytes(blend((r, g, b), a))
    if im.mode in ("I;16", "I", "RGB;16") or im.mode.startswith("I"): continue                                         # Pillow reduces 16-bit differently from the high-byte rule
    checked += 1
    if bytes(got) != exp: bad += 1; print("GENERATOR DISAGREES WITH PILLOW:", name, im.mode, (w, h))
print(f"{n} PNG files written; {checked} valid ones also decoded by Pillow, {'generator DISAGREES' if bad else 'generator agrees'}")
sys.exit(1 if bad else 0)
