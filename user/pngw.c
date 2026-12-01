#include "pngw.h"
static void put32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)(v >> 24); b[1] = (uint8_t)(v >> 16); b[2] = (uint8_t)(v >> 8); b[3] = (uint8_t)v; }
static uint32_t crc_step(const pngw_t *p, uint32_t crc, const uint8_t *d, uint32_t n) { for (uint32_t i = 0; i < n; ++i) crc = p->crc_table[(crc ^ d[i]) & 0xFF] ^ (crc >> 8); return crc; }
static int out(pngw_t *p, const void *d, uint32_t n, int in_chunk) {
    if (p->failed) return 1;
    if (in_chunk) p->crc = crc_step(p, p->crc, (const uint8_t *)d, n);
    if (p->write(p->ctx, d, n)) { p->failed = 1; return 1; }
    return 0;
}
static int chunk(pngw_t *p, const char type[4], const uint8_t *data, uint32_t n) {                 /* a complete chunk from memory */
    uint8_t len[4], crc[4]; put32(len, n);
    if (out(p, len, 4, 0)) return 1;
    p->crc = 0xFFFFFFFFu;
    if (out(p, type, 4, 1) || (n && out(p, data, n, 1))) return 1;
    put32(crc, p->crc ^ 0xFFFFFFFFu);
    return out(p, crc, 4, 0);
}
int pngw_begin(pngw_t *p, int (*write)(void *, const void *, uint32_t), void *ctx, uint32_t w, uint32_t h) {
    if (!w || !h || w > 0x7FFFFFFFu / 4 || h > 0x7FFFFFFFu) return 1;
    p->write = write; p->ctx = ctx; p->w = w; p->h = h; p->rows_done = 0; p->fill = 0; p->started_idat = 0; p->failed = 0; p->adler_a = 1; p->adler_b = 0;
    if (3u * w + 1u > PNGW_BLOCK) return 1;                                                           /* one row must fit a block */
    for (uint32_t n = 0; n < 256; ++n) { uint32_t c = n; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; p->crc_table[n] = c; }
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (out(p, sig, 8, 0)) return 1;
    uint8_t ihdr[13]; put32(ihdr, w); put32(ihdr + 4, h); ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;      /* 8-bit, truecolour, deflate, standard filtering, no interlace */
    return chunk(p, "IHDR", ihdr, 13);
}
static int flush(pngw_t *p, int final) {                                                          /* the buffered bytes as one stored deflate block in one IDAT chunk */
    uint32_t n = p->fill, extra = (p->started_idat ? 0 : 2) + 5 + (final ? 4 : 0); uint8_t len[4], hdr[7], tail[4], crc[4]; uint32_t hn = 0;
    put32(len, n + extra);
    if (out(p, len, 4, 0)) return 1;
    p->crc = 0xFFFFFFFFu;
    if (out(p, "IDAT", 4, 1)) return 1;
    if (!p->started_idat) { hdr[hn++] = 0x78; hdr[hn++] = 0x01; p->started_idat = 1; }                  /* zlib header: deflate, 32 KiB window, no compression */
    hdr[hn++] = final ? 1 : 0; hdr[hn++] = (uint8_t)n; hdr[hn++] = (uint8_t)(n >> 8); hdr[hn++] = (uint8_t)~n; hdr[hn++] = (uint8_t)(~n >> 8);
    if (out(p, hdr, hn, 1) || (n && out(p, p->blk, n, 1))) return 1;
    if (final) { put32(tail, p->adler_b << 16 | p->adler_a); if (out(p, tail, 4, 1)) return 1; }
    put32(crc, p->crc ^ 0xFFFFFFFFu);
    p->fill = 0;
    return out(p, crc, 4, 0);
}
int pngw_row(pngw_t *p, const uint32_t *rgb) {
    if (p->failed || p->rows_done >= p->h) return 1;
    uint32_t need = 1u + 3u * p->w;
    if (p->fill + need > PNGW_BLOCK && flush(p, 0)) return 1;
    uint8_t *d = p->blk + p->fill; uint32_t a = p->adler_a, b = p->adler_b;
    d[0] = 0;                                                                                         /* filter type 0: none */
    for (uint32_t x = 0; x < p->w; ++x) { uint32_t v = rgb[x]; d[1 + 3 * x] = (uint8_t)(v >> 16); d[2 + 3 * x] = (uint8_t)(v >> 8); d[3 + 3 * x] = (uint8_t)v; }
    for (uint32_t i = 0; i < need; ++i) { a += d[i]; if (a >= 65521u) a -= 65521u; b += a; if (b >= 65521u) b -= 65521u; }
    p->adler_a = a; p->adler_b = b; p->fill += need; ++p->rows_done;
    return 0;
}
int pngw_end(pngw_t *p) {
    if (p->failed || p->rows_done != p->h) return 1;
    if (flush(p, 1)) return 1;
    return chunk(p, "IEND", 0, 0);
}
