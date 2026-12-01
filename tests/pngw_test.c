#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/pngw.h"
/* Writes PNG files for a set of image sizes and patterns, plus the raw RGB each should decode to; tools/verify_png.py (Pillow and zlib) checks them. usage: pngw_test OUTDIR */
static FILE *f; static long fail_after = -1, written;
static int sink(void *ctx, const void *d, uint32_t n) { (void)ctx; if (fail_after >= 0 && (long)(written + n) > fail_after) return 1; written += n; return fwrite(d, 1, n, f) != n; }
static uint32_t px(int pat, uint32_t x, uint32_t y, uint32_t w) { uint32_t r = (x * 255 / (w > 1 ? w - 1 : 1)) & 255, g = (y * 7) & 255, b = ((x ^ y) * 13) & 255; if (pat == 1) return (uint32_t)((x * 2654435761u + y * 40503u) & 0xFFFFFF); if (pat == 2) return 0x102030; return r << 16 | g << 8 | b; }
int main(int argc, char **argv) {
    assert(argc == 2);
    static const uint32_t sizes[][2] = { { 1, 1 }, { 2, 3 }, { 7, 5 }, { 16, 16 }, { 100, 37 }, { 255, 256 }, { 640, 480 }, { 800, 600 }, { 1000, 1 }, { 1, 800 }, { 4000, 4 }, { 19999, 1 } };
    static pngw_t p; static uint32_t row[20000]; int n = 0; char mpath[512]; snprintf(mpath, sizeof mpath, "%s/manifest.txt", argv[1]); FILE *mf = fopen(mpath, "w"); assert(mf);
    for (unsigned s = 0; s < sizeof sizes / sizeof sizes[0]; ++s) for (int pat = 0; pat < 3; ++pat) {
        uint32_t w = sizes[s][0], h = sizes[s][1]; char path[512], raw[512]; snprintf(path, sizeof path, "%s/t%d.png", argv[1], n); snprintf(raw, sizeof raw, "%s/t%d.raw", argv[1], n);
        f = fopen(path, "wb"); FILE *rf = fopen(raw, "wb"); assert(f && rf); written = 0; fail_after = -1;
        assert(pngw_begin(&p, sink, 0, w, h) == 0);
        for (uint32_t y = 0; y < h; ++y) { for (uint32_t x = 0; x < w; ++x) row[x] = px(pat, x, y, w); assert(pngw_row(&p, row) == 0); for (uint32_t x = 0; x < w; ++x) { uint8_t t[3] = { (uint8_t)(row[x] >> 16), (uint8_t)(row[x] >> 8), (uint8_t)row[x] }; fwrite(t, 1, 3, rf); } }
        assert(pngw_row(&p, row) != 0);                                                        /* one row too many is refused */
        assert(pngw_end(&p) == 0); fclose(f); fclose(rf); printf("t%d %u %u\n", n, w, h); fprintf(mf, "t%d %u %u\n", n, w, h); ++n;
    }
    /* misuse and failure handling */
    f = fopen("/dev/null", "wb");
    assert(pngw_begin(&p, sink, 0, 0, 5) != 0 && pngw_begin(&p, sink, 0, 5, 0) != 0 && pngw_begin(&p, sink, 0, 30000, 1) != 0);            /* empty images and rows that cannot fit a block */
    assert(pngw_begin(&p, sink, 0, 4, 4) == 0 && pngw_row(&p, row) == 0 && pngw_end(&p) != 0);                                              /* ended early */
    for (long cut = 0; cut < 200; cut += 7) { written = 0; fail_after = cut; int r = pngw_begin(&p, sink, 0, 8, 8); for (int y = 0; y < 8 && r == 0; ++y) r = pngw_row(&p, row); if (r == 0) r = pngw_end(&p); assert(r != 0 || cut >= 150); if (r) assert(pngw_row(&p, row) != 0 && pngw_end(&p) != 0); }   /* a failing sink fails everything after it */
    fclose(f);
    fclose(mf); puts("png writer tests wrote files");
    return 0;
}
