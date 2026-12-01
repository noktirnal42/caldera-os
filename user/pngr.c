#include "pngr.h"
typedef struct {
    const png_src *src; inflate_t inf;
    uint8_t buf[512]; uint32_t bn, bi;                         /* read-ahead for the file */
    uint32_t chunk_left; uint32_t crc, crc_table[256]; int in_idat, idat_done, err, eof;
    uint32_t w, h, depth, ctype, bpp_bits, rowbytes, y, fill, palette_n; int saw_ihdr, saw_plte;
    uint8_t pal[256][3], pal_a[256];
    uint8_t cur[PNGR_MAX_W * 8 + 1], prev[PNGR_MAX_W * 8 + 1];     /* the filtered row being assembled and the previous unfiltered one (plus the filter byte) */
    uint32_t rgb[PNGR_MAX_W];
} dec_t;
static dec_t D;
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int fill_buf(dec_t *d) { if (d->eof) return 0; int r = d->src->read(d->src->ctx, d->buf, sizeof d->buf); if (r <= 0) { d->eof = 1; if (r < 0) d->err = PNG_E_TRUNCATED; return 0; } d->bn = (uint32_t)r; d->bi = 0; return 1; }
static int raw_byte(dec_t *d) { if (d->bi >= d->bn && !fill_buf(d)) return -1; return d->buf[d->bi++]; }
static int chunk_byte(dec_t *d) {                                                              /* the next data byte of the current chunk, CRC-tracked; -1 at its end */
    if (!d->chunk_left) return -1;
    int c = raw_byte(d); if (c < 0) { d->err = PNG_E_TRUNCATED; return -1; }
    d->crc = d->crc_table[(d->crc ^ (uint32_t)c) & 0xFF] ^ (d->crc >> 8); --d->chunk_left; return c;
}
static int read_n(dec_t *d, uint8_t *out, uint32_t n) { for (uint32_t i = 0; i < n; ++i) { int c = raw_byte(d); if (c < 0) return 0; out[i] = (uint8_t)c; } return 1; }
static int open_chunk(dec_t *d, uint8_t type[4], uint32_t *len) {                              /* reads length and type; 0 on error (d->err set) */
    uint8_t h[8]; if (!read_n(d, h, 8)) { d->err = PNG_E_TRUNCATED; return 0; }
    *len = be32(h); if (*len > 0x7FFFFFFFu) { d->err = PNG_E_CHUNK; return 0; }
    for (int i = 0; i < 4; ++i) type[i] = h[4 + i];
    d->crc = 0xFFFFFFFFu; for (int i = 0; i < 4; ++i) d->crc = d->crc_table[(d->crc ^ type[i]) & 0xFF] ^ (d->crc >> 8);
    d->chunk_left = *len; return 1;
}
static int close_chunk(dec_t *d) {                                                             /* skips unread data, then checks the CRC */
    while (d->chunk_left) { if (chunk_byte(d) < 0) return 0; }
    uint8_t c[4]; if (!read_n(d, c, 4)) { d->err = PNG_E_TRUNCATED; return 0; }
    if (be32(c) != (d->crc ^ 0xFFFFFFFFu)) { d->err = PNG_E_CHUNK; return 0; }
    return 1;
}
static int is(const uint8_t *t, const char *s) { return t[0] == (uint8_t)s[0] && t[1] == (uint8_t)s[1] && t[2] == (uint8_t)s[2] && t[3] == (uint8_t)s[3]; }
static uint32_t blend(uint32_t r, uint32_t g, uint32_t b, uint32_t a, uint32_t bg) {           /* colour over the background by alpha, truncating */
    if (a == 255) return r << 16 | g << 8 | b;
    uint32_t br = bg >> 16 & 255, bgc = bg >> 8 & 255, bb = bg & 255;
    return ((r * a + br * (255 - a)) / 255) << 16 | ((g * a + bgc * (255 - a)) / 255) << 8 | ((b * a + bb * (255 - a)) / 255);
}
static uint32_t sample(const uint8_t *row, uint32_t idx, uint32_t depth) {                      /* sample number idx of a row, 1..16 bits (16 gives the high byte) */
    if (depth == 8) return row[idx]; if (depth == 16) return row[idx * 2];
    uint32_t per = 8 / depth, shift = 8 - depth * (idx % per + 1); return (row[idx / per] >> shift) & ((1u << depth) - 1u);
}
static int emit_row(dec_t *d) {
    uint32_t chans = d->ctype == 0 ? 1 : d->ctype == 2 ? 3 : d->ctype == 3 ? 1 : d->ctype == 4 ? 2 : 4, scale = d->depth < 8 && d->ctype != 3 ? 255u / ((1u << d->depth) - 1u) : 1u;
    const uint8_t *row = d->cur + 1;
    for (uint32_t x = 0; x < d->w; ++x) {
        uint32_t r, g, b, a = 255;
        if (d->ctype == 3) { uint32_t i = sample(row, x, d->depth); if (i >= d->palette_n) return 0; r = d->pal[i][0]; g = d->pal[i][1]; b = d->pal[i][2]; a = d->pal_a[i]; }
        else if (d->ctype == 0 || d->ctype == 4) { uint32_t v = sample(row, x * chans, d->depth) * scale; r = g = b = v; if (d->ctype == 4) a = sample(row, x * chans + 1, d->depth); }
        else { r = sample(row, x * chans, d->depth); g = sample(row, x * chans + 1, d->depth); b = sample(row, x * chans + 2, d->depth); if (d->ctype == 6) a = sample(row, x * chans + 3, d->depth); }
        d->rgb[x] = blend(r, g, b, a, d->src->background);
    }
    return 1;
}
static int paeth(int a, int b, int c) { int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p; return pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }
static int unfilter(dec_t *d) {
    uint8_t *cur = d->cur + 1, *up = d->prev + 1; uint32_t n = d->rowbytes, bpp = d->bpp_bits >= 8 ? d->bpp_bits / 8 : 1; uint8_t f = d->cur[0];
    if (f > 4) return 0;
    for (uint32_t i = 0; i < n; ++i) {
        int a = i >= bpp ? cur[i - bpp] : 0, b = up[i], c = i >= bpp ? up[i - bpp] : 0, x = cur[i];
        switch (f) { case 1: x += a; break; case 2: x += b; break; case 3: x += (a + b) / 2; break; case 4: x += paeth(a, b, c); break; default: break; }
        cur[i] = (uint8_t)x;
    }
    return 1;
}
static int put_pixels(void *ctx, const uint8_t *data, uint32_t n) {                              /* inflate output: assemble rows, unfilter, emit */
    dec_t *d = ctx;
    while (n) {
        uint32_t need = d->rowbytes + 1 - d->fill, take = n < need ? n : need;
        for (uint32_t i = 0; i < take; ++i) d->cur[d->fill + i] = data[i];
        d->fill += take; data += take; n -= take;
        if (d->fill == d->rowbytes + 1) {
            if (d->y >= d->h) { d->err = PNG_E_DATA; return 1; }                               /* more data than rows */
            if (!unfilter(d) || !emit_row(d)) { d->err = PNG_E_DATA; return 1; }
            if (d->src->row(d->src->user, d->y, d->rgb)) { d->err = PNG_E_ABORT; return 1; }
            for (uint32_t i = 0; i <= d->rowbytes; ++i) d->prev[i] = d->cur[i];
            d->fill = 0; ++d->y;
        }
    }
    return 0;
}
static int idat_byte(void *ctx) {                                                              /* the zlib stream across consecutive IDAT chunks */
    dec_t *d = ctx;
    for (;;) {
        if (d->err) return -1;
        if (d->in_idat) { int c = chunk_byte(d); if (c >= 0) return c; if (d->err) return -1; if (!close_chunk(d)) return -1; d->in_idat = 0; }
        uint8_t t[4]; uint32_t len; if (!open_chunk(d, t, &len)) return -1;
        if (is(t, "IDAT")) { d->in_idat = 1; continue; }
        d->idat_done = 1; d->err = PNG_E_DATA; return -1;                                       /* the zlib stream needs more bytes but the IDAT chunks ended */
    }
}
int png_decode(const png_src *src) {
    dec_t *d = &D; unsigned char *z = (unsigned char *)d; for (unsigned i = 0; i < sizeof *d; ++i) z[i] = 0;
    d->src = src;
    for (uint32_t n = 0; n < 256; ++n) { uint32_t c = n; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; d->crc_table[n] = c; }
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A }; uint8_t s8[8];
    if (!read_n(d, s8, 8)) return PNG_E_SIGNATURE;
    for (int i = 0; i < 8; ++i) if (s8[i] != sig[i]) return PNG_E_SIGNATURE;
    uint8_t type[4]; uint32_t len;
    for (;;) {                                                                                  /* chunks before the pixel data */
        if (!open_chunk(d, type, &len)) return d->err == PNG_E_TRUNCATED ? PNG_E_TRUNCATED : d->err;
        if (is(type, "IHDR")) {
            if (d->saw_ihdr || len != 13) return PNG_E_CHUNK;
            uint8_t h[13]; for (int i = 0; i < 13; ++i) { int c = chunk_byte(d); if (c < 0) return d->err ? d->err : PNG_E_TRUNCATED; h[i] = (uint8_t)c; }
            d->w = be32(h); d->h = be32(h + 4); d->depth = h[8]; d->ctype = h[9];
            if (h[10] != 0 || h[11] != 0) return PNG_E_UNSUPPORTED;
            if (h[12] != 0) return PNG_E_UNSUPPORTED;                                           /* interlaced */
            if (!d->w || !d->h) return PNG_E_CHUNK;
            if (d->w > PNGR_MAX_W || d->h > 0xFFFFu) return PNG_E_TOO_LARGE;
            uint32_t chans; switch (d->ctype) { case 0: chans = 1; break; case 2: chans = 3; break; case 3: chans = 1; break; case 4: chans = 2; break; case 6: chans = 4; break; default: return PNG_E_UNSUPPORTED; }
            int okdepth = d->depth == 8 || (d->depth == 16 && d->ctype != 3) || ((d->depth == 1 || d->depth == 2 || d->depth == 4) && (d->ctype == 0 || d->ctype == 3));
            if (!okdepth) return PNG_E_UNSUPPORTED;
            d->bpp_bits = chans * d->depth; d->rowbytes = (d->w * d->bpp_bits + 7) / 8; d->saw_ihdr = 1;
            for (uint32_t i = 0; i < 256; ++i) d->pal_a[i] = 255;
            if (src->start && src->start(src->user, d->w, d->h)) return PNG_E_ABORT;
        } else if (!d->saw_ihdr) return PNG_E_CHUNK;
        else if (is(type, "PLTE")) {
            if (len % 3 || len > 768 || len == 0) return PNG_E_CHUNK;
            d->palette_n = len / 3; for (uint32_t i = 0; i < len; ++i) { int c = chunk_byte(d); if (c < 0) return d->err ? d->err : PNG_E_TRUNCATED; d->pal[i / 3][i % 3] = (uint8_t)c; } d->saw_plte = 1;
        } else if (is(type, "tRNS") && d->ctype == 3) {
            if (len > 256) return PNG_E_CHUNK;
            for (uint32_t i = 0; i < len; ++i) { int c = chunk_byte(d); if (c < 0) return d->err ? d->err : PNG_E_TRUNCATED; d->pal_a[i] = (uint8_t)c; }
        } else if (is(type, "IDAT")) {
            if (d->ctype == 3 && !d->saw_plte) return PNG_E_CHUNK;
            d->in_idat = 1; break;
        } else if (is(type, "IEND")) return PNG_E_DATA;                                         /* no pixel data */
        if (!close_chunk(d)) return d->err ? d->err : PNG_E_CHUNK;
    }
    d->inf.get = idat_byte; d->inf.gctx = d; d->inf.put = put_pixels; d->inf.pctx = d;
    int r = inflate_zlib(&d->inf);
    if (d->err) return d->err;
    if (r != INF_OK) return r == INF_E_INPUT ? PNG_E_TRUNCATED : PNG_E_DATA;
    if (d->y != d->h || d->fill != 0) return PNG_E_DATA;                                        /* too little data */
    if (d->in_idat) {                                                                           /* the zlib stream ended: nothing may follow it in the IDAT chunks */
        if (d->chunk_left) return PNG_E_DATA;
        if (!close_chunk(d)) return d->err;
        d->in_idat = 0;
    }
    for (;;) {                                                                                  /* trailing chunks: skip ancillary ones, finish at IEND; more IDAT is an error */
        if (!open_chunk(d, type, &len)) return d->err;
        if (is(type, "IDAT")) return PNG_E_DATA;
        if (is(type, "IEND")) { if (len != 0) return PNG_E_CHUNK; return close_chunk(d) ? PNG_OK : d->err; }
        if (!close_chunk(d)) return d->err ? d->err : PNG_E_CHUNK;
    }
}
const char *png_error_text(int e) {
    switch (e) { case PNG_OK: return "OK"; case PNG_E_SIGNATURE: return "NOT A PNG FILE"; case PNG_E_CHUNK: return "DAMAGED PNG (CHUNK)"; case PNG_E_UNSUPPORTED: return "UNSUPPORTED PNG TYPE"; case PNG_E_TOO_LARGE: return "IMAGE TOO LARGE";
                 case PNG_E_DATA: return "DAMAGED PNG (DATA)"; case PNG_E_TRUNCATED: return "FILE TRUNCATED"; case PNG_E_ABORT: return "STOPPED"; default: return "ERROR"; }
}
