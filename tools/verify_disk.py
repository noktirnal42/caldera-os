#!/usr/bin/env python3
"""An independent checker for disks written by the kernel's installer code (kernel/gptw.c, kernel/fatfmt.c): everything is parsed from the bytes with Python's struct and zlib, nothing is shared with the C.
  verify_disk.py gpt IMAGE [FIRST_LBA:LAST_LBA:TYPE_GUID:NAME ...]   protective MBR, both headers and arrays (CRC-32, cross references, usable range), then compare the partitions with the expectation if given
  verify_disk.py fat32 IMAGE OFFSET_BYTES SIZE_BYTES [LABEL|-] [--fresh]   boot sector fields against the specification's formulas, FSInfo, backup boot sector, the first FAT entries, an empty or consistent root
Prints one line per check; exits non-zero on the first failure."""
import struct, sys, uuid, zlib
S = 512
def fail(m): print("FAIL:", m); sys.exit(1)
def ok(m): print("ok:  ", m)
def gpt(img, expect):
    d = open(img, "rb").read(); total = len(d) // S
    mbr = d[:S]
    if mbr[510:512] != b"\x55\xAA": fail("protective MBR signature")
    e = mbr[446:462]; boot, sh, ss, sc, typ, eh, es, ec, start, length = struct.unpack("<BBBBBBBBII", e)
    if typ != 0xEE or start != 1 or length != min(total - 1, 0xFFFFFFFF): fail(f"protective MBR entry (type {typ:#x} start {start} length {length})")
    if mbr[462:510] != bytes(48): fail("protective MBR has other partition entries")
    ok("protective MBR: one 0xEE partition from LBA 1 covering the disk")
    def header(lba):
        h = d[lba * S: lba * S + S]
        if h[:8] != b"EFI PART": fail(f"no GPT signature at LBA {lba}")
        rev, size, crc, res, my, other, first, last = struct.unpack_from("<IIIIQQQQ", h, 8)
        if rev != 0x10000 or size != 92 or res != 0: fail(f"header fields at LBA {lba}")
        raw = bytearray(h[:92]); raw[16:20] = bytes(4)
        if zlib.crc32(bytes(raw)) != crc: fail(f"header CRC at LBA {lba}")
        guid = h[56:72]; elba, n, esize, ecrc = struct.unpack_from("<QIII", h, 72)
        if h[92:S] != bytes(S - 92): fail(f"header padding at LBA {lba}")
        return dict(my=my, other=other, first=first, last=last, guid=guid, elba=elba, n=n, esize=esize, ecrc=ecrc)
    p, b = header(1), header(total - 1)
    if p["my"] != 1 or p["other"] != total - 1 or b["my"] != total - 1 or b["other"] != 1: fail("header cross references")
    if p["first"] != 34 or p["last"] != total - 34 or (p["first"], p["last"]) != (b["first"], b["last"]): fail("usable range")
    if p["guid"] != b["guid"] or p["n"] != 128 or p["esize"] != 128 or p["elba"] != 2 or b["elba"] != total - 33: fail("array location / disk GUID")
    ents = []
    for h, name in ((p, "primary"), (b, "backup")):
        arr = d[h["elba"] * S: h["elba"] * S + 128 * 128]
        if len(arr) != 16384 or zlib.crc32(arr) != h["ecrc"]: fail(f"{name} entry array CRC")
        ents.append(arr)
    if ents[0] != ents[1]: fail("primary and backup arrays differ")
    ok("headers, entry arrays and CRC-32s of both copies are consistent")
    parts = []
    for i in range(128):
        e = ents[0][i * 128:(i + 1) * 128]
        if e[:16] == bytes(16):
            if e != bytes(128): fail(f"entry {i} is unused but not zero")
            continue
        first, last, attr = struct.unpack_from("<QQQ", e, 32)
        name = e[56:128].decode("utf-16-le").rstrip("\0")
        if not (p["first"] <= first <= last <= p["last"]): fail(f"entry {i} outside the usable range")
        parts.append((first, last, str(uuid.UUID(bytes_le=e[:16])).upper(), name, str(uuid.UUID(bytes_le=e[16:32]))))
    for i, a in enumerate(parts):
        for b2 in parts[:i]:
            if a[0] <= b2[1] and b2[0] <= a[1]: fail("overlapping partitions")
    ok(f"{len(parts)} partition(s): " + ", ".join(f"{x[3]!r} {x[0]}-{x[1]}" for x in parts))
    if expect:
        want = []
        for s in expect:
            f1, l1, t, nm = s.split(":", 3); want.append((int(f1), int(l1), t.upper(), nm))
        if [(x[0], x[1], x[2], x[3]) for x in parts] != want: fail(f"partitions differ from the expectation {want}")
        ok("the partitions are exactly the expected ones")
def fat32(img, off, size, label, fresh=False):
    d = open(img, "rb").read()[off: off + size]; total = size // S
    b = d[:S]
    if b[510:512] != b"\x55\xAA" or b[0] not in (0xEB, 0xE9): fail("boot sector signature / jump")
    (bps, spc, rsv, nf, rootent, tot16, media, fsz16, spt, heads, hidden, tot32, fsz, flags, ver, root, fsinfo, backup) = struct.unpack_from("<HBHBHHBHHHIIIHHIHH", b, 11)
    if (bps, rsv, nf, rootent, tot16, media, fsz16, ver, root, fsinfo, backup) != (512, 32, 2, 0, 0, 0xF8, 0, 0, 2, 1, 6): fail("fixed BPB fields")
    if hidden != off // S or tot32 != total: fail(f"hidden sectors {hidden} / total {tot32}")
    want_spc = 1 if total <= 133000 else 2 if total <= 532480 else 8 if total <= 16777216 else 16 if total <= 33554432 else 32 if total <= 67108864 else 64
    if spc != want_spc: fail(f"sectors per cluster {spc}, the specification's table says {want_spc}")
    t2 = (256 * spc + nf) // 2; want_fsz = ((total - rsv) + t2 - 1) // t2
    if fsz != want_fsz: fail(f"FAT size {fsz}, formula says {want_fsz}")
    clusters = (total - rsv - nf * fsz) // spc
    if clusters < 65525: fail("fewer than 65525 clusters: not FAT32 by definition")
    if fsz * 128 < clusters + 2: fail("the FAT cannot hold every cluster")
    ok(f"BPB: {spc} sector(s)/cluster, {clusters} clusters, FAT size {fsz}, hidden {hidden}, total {tot32}")
    if b[64] != 0x80 or b[66] != 0x29 or b[82:90] != b"FAT32   ": fail("extended BPB signature / type string")
    if label is not None and b[71:82] != label.ljust(11).encode(): fail(f"volume label {b[71:82]!r}")
    ok("extended BPB (signature, volume label, 'FAT32   ')")
    if d[2 * S + 510: 3 * S] != b"\x55\xAA" or d[8 * S + 510: 9 * S] != b"\x55\xAA": fail("sector 2 / 8 signature")
    for sec in (3, 4, 5) + tuple(range(9, rsv)):
        if d[sec * S: (sec + 1) * S] != bytes(S): fail(f"reserved sector {sec} is not zero")
    ok("reserved area: sector 2 and its backup carry the signature, sectors 3-5 and 9-31 are zero")
    if d[6 * S: 7 * S] != b or d[8 * S: 9 * S] != d[2 * S: 3 * S]: fail("backup boot sector or continuation (sectors 6 and 8) differs from sectors 0 and 2")
    bf = d[7 * S: 8 * S]
    if struct.unpack_from("<I", bf, 0)[0] != 0x41615252 or struct.unpack_from("<I", bf, 484)[0] != 0x61417272 or struct.unpack_from("<I", bf, 508)[0] != 0xAA550000: fail("backup FSInfo signatures")
    ok("backup boot sector and continuation equal sectors 0 and 2; the backup FSInfo has valid signatures")
    fi = d[S: 2 * S]; lead, = struct.unpack_from("<I", fi, 0); struc, free, nxt = struct.unpack_from("<III", fi, 484); trail, = struct.unpack_from("<I", fi, 508)
    if lead != 0x41615252 or struc != 0x61417272 or trail != 0xAA550000: fail("FSInfo signatures")
    fats = [d[(rsv + f * fsz) * S: (rsv + (f + 1) * fsz) * S] for f in range(nf)]
    if fats[0] != fats[1]: fail("the two FATs differ")
    e = struct.unpack_from("<%dI" % (clusters + 2), fats[0], 0)
    if (e[0] & 0x0FFFFFFF, e[1] & 0x0FFFFFFF) != (0x0FFFFFF8, 0x0FFFFFFF) or (e[2] & 0x0FFFFFFF) == 0: fail("FAT entries 0-2 (media, end-of-chain, the root directory's first cluster is in use)")
    if fresh and (e[2] & 0x0FFFFFFF) < 0x0FFFFFF8: fail("a fresh volume's root directory is one cluster")
    counted = sum(1 for v in e[2:] if v & 0x0FFFFFFF == 0)
    if fresh and (free != counted or nxt != 3 or counted != clusters - 1): fail(f"a fresh volume must have FSInfo free = {clusters - 1} and next free = 3 (got {free}, {nxt}; the FAT shows {counted} free)")
    if free != counted and free != 0xFFFFFFFF: fail(f"FSInfo says {free} free clusters, the FAT has {counted}")          # 0xFFFFFFFF = unknown, which the specification allows (the kernel driver writes it once it has changed the FAT)
    root = d[(rsv + nf * fsz) * S: (rsv + nf * fsz) * S + S]
    if label is not None and not (root[:11] == label.ljust(11).encode() and root[11] == 0x08): fail("root directory's volume label entry")
    rootdata = d[(rsv + nf * fsz) * S: (rsv + nf * fsz + spc) * S]
    if fresh and rootdata[32:] != bytes(len(rootdata) - 32): fail("the root directory cluster of a fresh volume holds more than the label entry")
    ok(f"the two FATs are equal, start correctly, and the FAT has {counted} free clusters as FSInfo says or leaves it unknown (next free hint {nxt})")
if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) >= 2 and a[0] == "gpt": gpt(a[1], a[2:])
    elif len(a) >= 4 and a[0] == "fat32": fat32(a[1], int(a[2]), int(a[3]), a[4] if len(a) > 4 and a[4] != "-" else None, "--fresh" in a)
    else: print(__doc__); sys.exit(2)
