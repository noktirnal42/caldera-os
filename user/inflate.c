#include "inflate.h"
/* Canonical Huffman decoding in the style of zlib's "puff": codes are described by the count of codes of each length and the symbols in code order; a symbol is found by walking the lengths. */
static int bits(inflate_t *s, int need, uint32_t *out) {
    while (s->bitcnt < (uint32_t)need) { int c = s->get(s->gctx); if (c < 0) return INF_E_INPUT; s->bitbuf |= (uint32_t)c << s->bitcnt; s->bitcnt += 8; }
    *out = s->bitbuf & ((1u << need) - 1u); s->bitbuf >>= need; s->bitcnt -= (uint32_t)need; return 0;
}
static int build(uint16_t *count, uint16_t *sym, const uint8_t *len, int n) {                       /* returns <0 over-subscribed, 0 complete, >0 incomplete */
    for (int i = 0; i < 16; ++i) count[i] = 0;
    for (int i = 0; i < n; ++i) ++count[len[i]];
    if (count[0] == n) return 0;
    int left = 1;
    for (int l = 1; l < 16; ++l) { left <<= 1; left -= count[l]; if (left < 0) return -1; }
    uint16_t offs[16]; offs[1] = 0; for (int l = 1; l < 15; ++l) offs[l + 1] = (uint16_t)(offs[l] + count[l]);
    for (int i = 0; i < n; ++i) if (len[i]) sym[offs[len[i]]++] = (uint16_t)i;
    return left;
}
static int decode(inflate_t *s, const uint16_t *count, const uint16_t *sym) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; ++l) {
        uint32_t b; if (bits(s, 1, &b)) return INF_E_INPUT;
        code |= (int)b; int c = count[l];
        if (code - c < first) return sym[index + (code - first)];
        index += c; first += c; first <<= 1; code <<= 1;
    }
    return INF_E_DATA;
}
static int flush_out(inflate_t *s) { if (!s->flushn) return 0; int r = s->put(s->pctx, s->flushbuf, s->flushn); s->flushn = 0; return r ? INF_E_OUTPUT : 0; }
static int emit(inflate_t *s, uint8_t b) {
    s->window[s->wpos] = b; s->wpos = (s->wpos + 1) & 32767u; if (s->wfill < 32768u) ++s->wfill;
    s->adler_a += b; if (s->adler_a >= 65521u) s->adler_a -= 65521u; s->adler_b += s->adler_a; if (s->adler_b >= 65521u) s->adler_b -= 65521u;
    s->flushbuf[s->flushn++] = b; ++s->total_out;
    return s->flushn == sizeof s->flushbuf ? flush_out(s) : 0;
}
static const uint16_t LBASE[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const uint8_t LEXT[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const uint16_t DBASE[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const uint8_t DEXT[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
static int codes(inflate_t *s) {                                                                    /* one block of literals and matches */
    for (;;) {
        int sym = decode(s, s->lcount, s->lsym); if (sym < 0) return sym;
        if (sym < 256) { int r = emit(s, (uint8_t)sym); if (r) return r; }
        else if (sym == 256) return 0;
        else {
            sym -= 257; if (sym >= 29) return INF_E_DATA;
            uint32_t extra, len, dist; if (bits(s, LEXT[sym], &extra)) return INF_E_INPUT; len = (uint32_t)LBASE[sym] + extra;
            int ds = decode(s, s->dcount, s->dsym); if (ds < 0) return ds; if (ds >= 30) return INF_E_DATA;
            if (bits(s, DEXT[ds], &extra)) return INF_E_INPUT; dist = (uint32_t)DBASE[ds] + extra;
            if (dist > s->wfill) return INF_E_DATA;                                                  /* a match reaching before the start of the data */
            while (len--) { int r = emit(s, s->window[(s->wpos - dist) & 32767u]); if (r) return r; }
        }
    }
}
static int fixed_tables(inflate_t *s) {
    uint8_t l[288]; for (int i = 0; i < 144; ++i) l[i] = 8; for (int i = 144; i < 256; ++i) l[i] = 9; for (int i = 256; i < 280; ++i) l[i] = 7; for (int i = 280; i < 288; ++i) l[i] = 8;
    build(s->lcount, s->lsym, l, 288);
    uint8_t d[30]; for (int i = 0; i < 30; ++i) d[i] = 5; build(s->dcount, s->dsym, d, 30);
    return 0;
}
static int dynamic_tables(inflate_t *s) {
    static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    uint32_t nlen, ndist, ncode, v; uint8_t lengths[320]; uint16_t cc[16], cs[19];
    if (bits(s, 5, &v)) return INF_E_INPUT; nlen = v + 257; if (bits(s, 5, &v)) return INF_E_INPUT; ndist = v + 1; if (bits(s, 4, &v)) return INF_E_INPUT; ncode = v + 4;
    if (nlen > 286 || ndist > 30) return INF_E_DATA;
    uint32_t i; for (i = 0; i < 19; ++i) lengths[i] = 0;
    for (i = 0; i < ncode; ++i) { if (bits(s, 3, &v)) return INF_E_INPUT; lengths[order[i]] = (uint8_t)v; }
    if (build(cc, cs, lengths, 19) != 0) return INF_E_DATA;                                          /* the code-length code must be complete */
    uint8_t all[320]; i = 0;
    while (i < nlen + ndist) {
        int sym = decode(s, cc, cs); if (sym < 0) return sym;
        if (sym < 16) all[i++] = (uint8_t)sym;
        else {
            uint8_t prev = 0; uint32_t rep;
            if (sym == 16) { if (i == 0) return INF_E_DATA; prev = all[i - 1]; if (bits(s, 2, &v)) return INF_E_INPUT; rep = 3 + v; }
            else if (sym == 17) { if (bits(s, 3, &v)) return INF_E_INPUT; rep = 3 + v; }
            else { if (bits(s, 7, &v)) return INF_E_INPUT; rep = 11 + v; }
            if (i + rep > nlen + ndist) return INF_E_DATA;
            while (rep--) all[i++] = prev;
        }
    }
    if (all[256] == 0) return INF_E_DATA;                                                             /* no end-of-block code */
    int e = build(s->lcount, s->lsym, all, (int)nlen); if (e < 0 || (e > 0 && nlen - s->lcount[0] != 1)) return INF_E_DATA;
    e = build(s->dcount, s->dsym, all + nlen, (int)ndist); if (e < 0 || (e > 0 && ndist - s->dcount[0] != 1)) return INF_E_DATA;
    return 0;
}
static int blocks(inflate_t *s) {                                                                  /* every deflate block up to and including the last, then the output flushed */
    int last;
    do {
        uint32_t v; if (bits(s, 1, &v)) return INF_E_INPUT; last = (int)v; if (bits(s, 2, &v)) return INF_E_INPUT;
        int r;
        if (v == 0) {                                                                                 /* stored */
            s->bitbuf = 0; s->bitcnt = 0;                                                             /* skip to the byte boundary */
            int a = s->get(s->gctx), b = s->get(s->gctx), c = s->get(s->gctx), d = s->get(s->gctx);
            if (a < 0 || b < 0 || c < 0 || d < 0) return INF_E_INPUT;
            uint32_t len = (uint32_t)(a | b << 8), nlen = (uint32_t)(c | d << 8); if ((len ^ 0xFFFFu) != nlen) return INF_E_DATA;
            while (len--) { int x = s->get(s->gctx); if (x < 0) return INF_E_INPUT; r = emit(s, (uint8_t)x); if (r) return r; }
        } else if (v == 1) { fixed_tables(s); r = codes(s); if (r) return r; }
        else if (v == 2) { r = dynamic_tables(s); if (r) return r; r = codes(s); if (r) return r; }
        else return INF_E_DATA;
    } while (!last);
    return flush_out(s);
}
static void reset(inflate_t *s) { s->wpos = s->wfill = 0; s->bitbuf = s->bitcnt = 0; s->adler_a = 1; s->adler_b = 0; s->flushn = 0; s->total_out = 0; }
int inflate_raw(inflate_t *s) { reset(s); return blocks(s); }
int inflate_zlib(inflate_t *s) {
    reset(s);
    int c0 = s->get(s->gctx), c1 = s->get(s->gctx);
    if (c0 < 0 || c1 < 0) return INF_E_INPUT;
    if ((c0 & 15) != 8 || (c0 >> 4) > 7 || ((c0 << 8 | c1) % 31) != 0 || (c1 & 0x20)) return INF_E_HEADER;      /* deflate, window <= 32 KiB, valid check bits, no preset dictionary */
    { int r = blocks(s); if (r) return r; }
    s->bitbuf = 0; s->bitcnt = 0;                                                                     /* the Adler-32 starts on a byte boundary */
    uint32_t want = 0; for (int i = 0; i < 4; ++i) { int x = s->get(s->gctx); if (x < 0) return INF_E_INPUT; want = want << 8 | (uint32_t)x; }
    return want == (s->adler_b << 16 | s->adler_a) ? INF_OK : INF_E_CHECK;
}
