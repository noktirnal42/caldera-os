#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/pngr.h"
/* usage: pngr_test CORPUS_DIR   (made by tools/gen_png_corpus.py) */
typedef struct { const uint8_t *p; size_t n, i; int chunk; } mem_t;
static int mread(void *c, void *buf, uint32_t n) { mem_t *m = c; size_t left = m->n - m->i; size_t take = left < n ? left : n; if (m->chunk && take > (size_t)m->chunk) take = (size_t)m->chunk; memcpy(buf, m->p + m->i, take); m->i += take; return (int)take; }
typedef struct { uint32_t w, h, rows, bad_order; uint8_t *rgb; size_t cap; int abort_at; } out_t;
static int start(void *u, uint32_t w, uint32_t h) { out_t *o = u; o->w = w; o->h = h; return 0; }
int refuse_start(void *u, uint32_t w, uint32_t h) { (void)u; (void)w; (void)h; return 1; }
static int row(void *u, uint32_t y, const uint32_t *px) { out_t *o = u; if (y != o->rows || y >= o->h) o->bad_order = 1; if (o->abort_at >= 0 && (int)y == o->abort_at) return 1; if ((y + 1) * o->w * 3 <= o->cap) for (uint32_t x = 0; x < o->w; ++x) { o->rgb[(y * o->w + x) * 3] = (uint8_t)(px[x] >> 16); o->rgb[(y * o->w + x) * 3 + 1] = (uint8_t)(px[x] >> 8); o->rgb[(y * o->w + x) * 3 + 2] = (uint8_t)px[x]; } ++o->rows; return 0; }
static uint8_t *slurp(const char *path, size_t *n) { FILE *f = fopen(path, "rb"); if (!f) return 0; fseek(f, 0, SEEK_END); long l = ftell(f); fseek(f, 0, SEEK_SET); uint8_t *b = malloc((size_t)l + 1); assert(fread(b, 1, (size_t)l, f) == (size_t)l); fclose(f); *n = (size_t)l; return b; }
static int decode(const uint8_t *data, size_t n, out_t *o, int chunk) { mem_t m = { data, n, 0, chunk }; png_src s = { mread, &m, 0x0E1012, start, row, o }; o->w = o->h = o->rows = o->bad_order = 0; return png_decode(&s); }
static uint32_t crc32_of(const uint8_t *d, size_t n) { uint32_t c = 0xFFFFFFFFu; for (size_t i = 0; i < n; ++i) { c ^= d[i]; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; } return ~c; }
int main(int argc, char **argv) {
    assert(argc == 2);
    static uint8_t rgb[4096 * 8 * 3 * 4]; out_t o = { 0, 0, 0, 0, rgb, sizeof rgb, -1 };
    char path[600], line[200]; snprintf(path, sizeof path, "%s/manifest.txt", argv[1]); FILE *mf = fopen(path, "r"); assert(mf);
    long ok = 0, err = 0, uns = 0; static uint8_t *last_ok; static size_t last_ok_n; (void)last_ok; (void)last_ok_n;
    while (fgets(line, sizeof line, mf)) {
        char name[64], st[16]; unsigned w, h; if (sscanf(line, "%63s %u %u %15s", name, &w, &h, st) != 4) continue;
        snprintf(path, sizeof path, "%s/%s.png", argv[1], name); size_t n; uint8_t *png = slurp(path, &n); assert(png);
        for (int chunk = 0; chunk < 2; ++chunk) {                                                                 /* whole-buffer reads and 1-byte reads: the read-ahead must not matter */
            int r = decode(png, n, &o, chunk ? 1 : 0);
            if (!strcmp(st, "ok")) {
                snprintf(path, sizeof path, "%s/%s.rgb", argv[1], name); size_t en; uint8_t *exp = slurp(path, &en); assert(exp);
                if (r != PNG_OK || o.rows != h || o.w != w || en != (size_t)w * h * 3 || memcmp(rgb, exp, en) || o.bad_order) { printf("MISMATCH %s: result %d (%s), rows %u/%u\n", name, r, png_error_text(r), o.rows, h); return 1; }
                free(exp); if (!chunk) ++ok;
            } else if (!strcmp(st, "unsupported")) { if (r != PNG_E_UNSUPPORTED) { printf("%s: expected UNSUPPORTED, got %d\n", name, r); return 1; } if (!chunk) ++uns; }
            else { if (r == PNG_OK) { printf("DAMAGED FILE ACCEPTED: %s\n", name); return 1; } if (o.bad_order) { printf("rows out of order in %s\n", name); return 1; } if (!chunk) ++err; }
        }
        free(png);
    }
    fclose(mf);
    printf("png reader: %ld valid files decoded exactly (also one byte at a time), %ld damaged files refused, %ld unsupported refused\n", ok, err, uns);
    /* aborting from a callback stops at once */
    { snprintf(path, sizeof path, "%s/manifest.txt", argv[1]); }
    /* damage that keeps every CRC valid (the chunk is changed and its CRC recomputed): the decoder may accept or refuse, but must never crash, overrun, or report success with the wrong number of rows */
    { srand(21); mf = fopen(argv[1] ? (snprintf(path, sizeof path, "%s/manifest.txt", argv[1]), path) : 0, "r"); long tried = 0, accepted = 0;
      while (fgets(line, sizeof line, mf)) {
          char name[64], st[16]; unsigned w, h; if (sscanf(line, "%63s %u %u %15s", name, &w, &h, st) != 4 || strcmp(st, "ok")) continue;
          snprintf(path, sizeof path, "%s/%s.png", argv[1], name); size_t n; uint8_t *png = slurp(path, &n); assert(png);
          for (int round = 0; round < 40; ++round) {
              uint8_t *m = malloc(n); memcpy(m, png, n); size_t pos = 8; int target = rand() % 6, idx = 0; size_t tp = 0, tl = 0;
              while (pos + 12 <= n) { size_t ln = (size_t)m[pos] << 24 | (size_t)m[pos + 1] << 16 | (size_t)m[pos + 2] << 8 | m[pos + 3]; if (pos + 12 + ln > n) break; if (idx == target || (!tp && pos + 12 + ln + 12 >= n)) { tp = pos; tl = ln; } pos += 12 + ln; ++idx; }
              if (tp && tl) { int flips = 1 + rand() % 3; for (int k = 0; k < flips; ++k) m[tp + 8 + (size_t)rand() % tl] ^= (uint8_t)(1 << (rand() % 8)); uint32_t c = crc32_of(m + tp + 4, 4 + tl); m[tp + 8 + tl] = (uint8_t)(c >> 24); m[tp + 9 + tl] = (uint8_t)(c >> 16); m[tp + 10 + tl] = (uint8_t)(c >> 8); m[tp + 11 + tl] = (uint8_t)c; }
              int r = decode(m, n, &o, (round & 1) ? 7 : 0); ++tried;
              if (r == PNG_OK) { ++accepted; assert(o.rows == o.h && !o.bad_order); }
              free(m);
          }
          free(png);
      }
      fclose(mf); printf("png reader: %ld CRC-valid damaged files: %ld accepted with the right row count, the rest refused, none crashed\n", tried, accepted); }
    /* a decoder callback can stop the decode */
    { /* a callback can stop the decode: from `row` (here on the second row) and from `start`; and `start` may be absent */
      snprintf(path, sizeof path, "%s/manifest.txt", argv[1]); FILE *m2 = fopen(path, "r"); assert(m2); char nm[64], st[16]; unsigned w, h; int done = 0;
      while (!done && fgets(line, sizeof line, m2)) if (sscanf(line, "%63s %u %u %15s", nm, &w, &h, st) == 4 && !strcmp(st, "ok") && h >= 3) done = 1;
      fclose(m2); assert(done); snprintf(path, sizeof path, "%s/%s.png", argv[1], nm); size_t n; uint8_t *png = slurp(path, &n); assert(png);
      o.abort_at = 1; mem_t mm = { png, n, 0, 0 }; png_src s = { mread, &mm, 0, start, row, &o }; o.w = o.h = o.rows = o.bad_order = 0; assert(png_decode(&s) == PNG_E_ABORT && o.rows == 1);
      o.abort_at = -1; mm.i = 0; o.w = o.h = o.rows = o.bad_order = 0; png_src s2 = { mread, &mm, 0, 0, row, &o }; o.w = h; assert(png_decode(&s2) == PNG_OK && o.rows == h);
      free(png); }
    { /* the start callback refusing stops everything before any row */
      snprintf(path, sizeof path, "%s/c0.png", argv[1]); size_t n; uint8_t *png = slurp(path, &n); assert(png); mem_t mm = { png, n, 0, 0 };
      png_src s = { mread, &mm, 0, refuse_start, row, &o }; o.rows = 0; o.abort_at = -1; assert(png_decode(&s) == PNG_E_ABORT && o.rows == 0); free(png); }
    puts("png reader tests passed");
    return 0;
}
