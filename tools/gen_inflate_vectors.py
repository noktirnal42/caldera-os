#!/usr/bin/env python3
"""Reference vectors for user/inflate.c from Python's zlib (an independent implementation): many valid streams (levels 0-9, fixed-Huffman, Huffman-only, RLE, tiny and large, random and repetitive data)
and many corrupted ones (bit flips, truncation, appended junk), each with what zlib does with it. usage: gen_inflate_vectors.py OUT [cases] [seed]
Line format: "STATUS HEX_INPUT HEX_OUTPUT": STATUS ok (zlib decoded it; the output follows) or err (zlib refused it)."""
import random, sys, zlib
rnd = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 1)
def data(rnd):
    k = rnd.randrange(8); n = rnd.choice([0, 1, 2, 5, 100, 1000, 5000, 40000, 70000])
    if k == 0: return bytes(rnd.randrange(256) for _ in range(n))
    if k == 1: return bytes([rnd.randrange(256)]) * n
    if k == 2: return (b"the quick brown fox jumps over the lazy dog " * (n // 40 + 1))[:n]
    if k == 3: return bytes((i * 7 + (i >> 8)) & 255 for i in range(n))
    if k == 4: return bytes(rnd.choice(b"ab") for _ in range(n))
    if k == 5: return bytes(rnd.choice(b"abcdefgh \n") for _ in range(n))
    if k == 6: return bytes((i // 3) & 255 for i in range(n))
    return bytes(rnd.randrange(4) * 64 for _ in range(n))
def compress(d, rnd):
    level = rnd.choice([0, 1, 2, 3, 4, 6, 9, -1]); strat = rnd.choice([zlib.Z_DEFAULT_STRATEGY, zlib.Z_FILTERED, zlib.Z_HUFFMAN_ONLY, zlib.Z_RLE, zlib.Z_FIXED])
    wbits = rnd.choice([15, 15, 15, 12, 9]); co = zlib.compressobj(level, zlib.DEFLATED, wbits, 8, strat)
    out = b""
    pos = 0
    while pos < len(d):
        step = rnd.choice([100, 5000, 70000]); out += co.compress(d[pos:pos + step]); pos += step
    return out + co.flush()
def zref(b):
    do = zlib.decompressobj()
    try:
        out = do.decompress(b)
        if not do.eof: return None
        return out
    except zlib.error: return None

class Bits:
    def __init__(self): self.v = 0; self.n = 0
    def bits(self, value, n):                                         # LSB first (header fields, extra bits)
        self.v |= (value & ((1 << n) - 1)) << self.n; self.n += n
    def code(self, c, n):                                             # Huffman codes go MSB first
        for i in range(n - 1, -1, -1): self.bits((c >> i) & 1, 1)
    def bytes(self):
        return self.v.to_bytes((self.n + 7) // 8, "little") if self.n else b""
def fixed_sym(b, sym):
    if sym < 144: b.code(0x30 + sym, 8)
    elif sym < 256: b.code(0x190 + sym - 144, 9)
    elif sym < 280: b.code(sym - 256, 7)
    else: b.code(0xC0 + sym - 280, 8)
def crafted():
    out = []
    def fx(*syms_and_dists):
        b = Bits(); b.bits(1, 1); b.bits(1, 2)
        for item in syms_and_dists:
            if isinstance(item, tuple): b.code(item[1], 5)              # a distance code (5 bits, MSB first)
            else: fixed_sym(b, item)
        return b
    out.append(fx(286).bytes()); out.append(fx(287).bytes())                              # reserved length symbols
    out.append(fx(97, 257, (0, 30)).bytes() + b"\0\0"); out.append(fx(97, 257, (0, 31)).bytes() + b"\0\0")   # reserved distance codes
    out.append(fx(97, 257, (0, 1), 256).bytes())                                           # distance 2 after one byte: before the start of the data
    out.append(fx(257, (0, 0), 256).bytes())                                               # a match with nothing before it
    def dyn(hlit, hdist, hclen, cl_lengths, body):
        b = Bits(); b.bits(1, 1); b.bits(2, 2); b.bits(hlit, 5); b.bits(hdist, 5); b.bits(hclen, 4)
        order = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15]
        for i in range(hclen + 4): b.bits(cl_lengths.get(order[i], 0), 3)
        body(b); return b.bytes() + b"\0" * 8
    out.append(dyn(30, 0, 15, {i: 4 for i in range(16)}, lambda b: None))                    # 287 literal/length codes: too many
    out.append(dyn(0, 30, 15, {i: 4 for i in range(16)}, lambda b: None))                    # 31 distance codes: too many
    out.append(dyn(0, 0, 15, {i: 1 for i in range(19)}, lambda b: None))                     # over-subscribed code-length code
    out.append(dyn(0, 0, 0, {16: 2}, lambda b: None))                                        # incomplete code-length code
    out.append(dyn(0, 0, 15, {0: 1, 16: 1}, lambda b: (b.code(1, 1), b.bits(0, 2))))          # repeat-previous (16) as the very first length
    def too_many(b):
        for _ in range(2): b.code(1, 1); b.bits(127, 7)                                       # two maximal "repeat zero 138 times" (18) overrun 258 lengths
    out.append(dyn(0, 0, 15, {0: 1, 18: 1}, too_many))
    def no_eob(b):                                                                           # 97 zeros, two 1-bit codes (a, b), zeros to 257, one distance code: the end-of-block symbol has no code
        for _ in range(97): b.code(0, 1)
        b.code(1, 1); b.code(1, 1)
        for _ in range(257 - 99): b.code(0, 1)
        b.code(1, 1)
    out.append(dyn(0, 0, 15, {0: 1, 1: 1}, no_eob))
    def oversub_lit(b):                                                                      # three 1-bit literal codes: over-subscribed
        for _ in range(97): b.code(0, 1)
        for _ in range(3): b.code(1, 1)
        for _ in range(257 - 100): b.code(0, 1)
        b.code(1, 1)
    out.append(dyn(0, 0, 15, {0: 1, 1: 1}, oversub_lit))
    def incomplete_cl(b):                                                                     # otherwise a perfectly good block that outputs "a": only the code-length code is incomplete
        for _ in range(97): b.code(0, 2)
        b.code(1, 2)
        for _ in range(158): b.code(0, 2)
        b.code(1, 2); b.code(1, 2)                                                            # the end-of-block length and the single distance length
        b.code(0, 1); b.code(1, 1)                                                            # literal 'a' (code 0), then end of block (code 1)
    out.append(dyn(0, 0, 15, {0: 2, 1: 2}, incomplete_cl))
    # complete dynamic blocks with one limit exceeded each: the 287th literal/length code and the 31st distance code (RFC 1951 allows 286 and 30; zlib refuses more)
    def canonical(lengths):
        count = {}; [count.__setitem__(l, count.get(l, 0) + 1) for l in lengths if l]
        code = 0; nxt = {}
        for l in range(1, 16): code = (code + count.get(l - 1, 0) * (l > 1)) << 1 if l > 1 else 0; nxt[l] = code
        nxt = {}; code = 0
        for l in range(1, 16):
            code = (code + count.get(l - 1, 0)) << 1 if l > 1 else 0; nxt[l] = code
        out = {}
        for sym, l in enumerate(lengths):
            if l: out[sym] = (nxt[l], l); nxt[l] += 1
        return out
    def solve(n, total):                                                                    # n code lengths whose Kraft sum is `total`/2^15
        import itertools
        for a in range(0, n + 1):
            for la in range(2, 12):
                for lb in range(la + 1, 13):
                    rest = n - a
                    if a * (1 << (15 - la)) + rest * (1 << (15 - lb)) == total: return [la] * a + [lb] * rest
        return None
    def full_dyn(lit_lengths, dist_lengths, hlit, hdist, data):
        cl_len = [4] * 13 + [5] * 6; cl = canonical(cl_len)                                  # 19 symbols, complete (13/16 + 6/32)
        b = Bits(); b.bits(1, 1); b.bits(2, 2); b.bits(hlit, 5); b.bits(hdist, 5); b.bits(15, 4)
        order = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15]
        for i in range(19): b.bits(cl_len[order[i]], 3)
        for l in lit_lengths + dist_lengths: b.code(*cl[l])
        lc = canonical(lit_lengths); dc = canonical(dist_lengths)
        data(b, lc, dc); return b.bytes() + b"\0" * 4
    lit287 = [1] + solve(286, 1 << 14)                                                       # symbol 0 takes half; 286 more symbols share the other half
    assert lit287 and len(lit287) == 287 and sum(1 << (15 - l) for l in lit287) == 1 << 15
    out.append(full_dyn(lit287, [1], 30, 0, lambda b, lc, dc: (b.code(*lc[0]), b.code(*lc[256]))))
    dist31 = [1] + solve(30, 1 << 14); assert len(dist31) == 31 and sum(1 << (15 - l) for l in dist31) == 1 << 15
    out.append(full_dyn([1] * 1 + [0] * 96 + [1] + [0] * 0, dist31, 0, 30, lambda b, lc, dc: (b.code(*lc[0]), b.code(*lc[97]))) if False else full_dyn([0] * 97 + [1] + [0] * 158 + [1], dist31, 0, 30, lambda b, lc, dc: (b.code(*lc[97]), b.code(*lc[256]))))
    return out
n = int(sys.argv[2]) if len(sys.argv) > 2 else 600
with open(sys.argv[1], "w") as f:
    cases = [zlib.compress(b"")]
    for _ in range(n):
        d = data(rnd); z = compress(d, rnd); cases.append(z)
        for _ in range(3):
            m = bytearray(z)
            if not m: continue
            k = rnd.randrange(4)
            if k == 0: m[rnd.randrange(len(m))] ^= 1 << rnd.randrange(8)
            elif k == 1: m = m[:rnd.randrange(len(m) + 1)]
            elif k == 2: m += bytes(rnd.randrange(256) for _ in range(rnd.randrange(1, 6)))
            else:
                for _ in range(rnd.randrange(1, 4)): m[rnd.randrange(len(m))] = rnd.randrange(256)
            cases.append(bytes(m))
    def zraw(b):
        do = zlib.decompressobj(-15)
        try:
            out = do.decompress(b)
            return out if do.eof else None
        except zlib.error: return None
    for raw in crafted():                                                 # hand-assembled streams with exactly one structural defect each
        r = zraw(raw); f.write(("rawerr %s -\n" % raw.hex()) if r is None else ("rawok %s %s\n" % (raw.hex(), r.hex() or "-")))
    for z in cases:                                                       # bare deflate streams (no zlib header or checksum): structure errors are not hidden behind the Adler-32 check
        raw = z[2:-4] if len(z) > 6 else z
        r = zraw(raw); f.write(("rawerr %s -\n" % (raw.hex() or "-")) if r is None else ("rawok %s %s\n" % (raw.hex() or "-", r.hex() or "-")))
    for z in cases:
        r = zref(z)
        f.write(("err %s -\n" % (z.hex() or "-")) if r is None else ("ok %s %s\n" % (z.hex() or "-", r.hex() or "-")))
