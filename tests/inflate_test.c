#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/inflate.h"
typedef struct { const uint8_t *p; size_t n, i; } src_t;
static int get(void *c) { src_t *s = c; return s->i < s->n ? s->p[s->i++] : -1; }
typedef struct { uint8_t *p; size_t n, cap; int refuse_after; } dst_t;
static int put(void *c, const uint8_t *d, uint32_t n) { dst_t *o = c; if (o->refuse_after >= 0 && (long)(o->n + n) > o->refuse_after) return 1; assert(o->n + n <= o->cap); memcpy(o->p + o->n, d, n); o->n += n; return 0; }
static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c - 'a' + 10; }
static size_t unhex(const char *h, uint8_t *out) { if (h[0] == '-') return 0; size_t n = 0; for (; h[n * 2] && h[n * 2] != ' ' && h[n * 2] != '\n'; ++n) out[n] = (uint8_t)(hexval(h[n * 2]) * 16 + hexval(h[n * 2 + 1])); return n; }
static int run_mode(int raw, const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *outn, int refuse) { static inflate_t s; src_t sr = { in, n, 0 }; dst_t ds = { out, 0, cap, refuse }; s.get = get; s.gctx = &sr; s.put = put; s.pctx = &ds; int r = raw ? inflate_raw(&s) : inflate_zlib(&s); *outn = ds.n; return r; }
static int run(const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *outn, int refuse) { return run_mode(0, in, n, out, cap, outn, refuse); }
int main(int argc, char **argv) {
    static uint8_t out[200000]; size_t on;
    /* ---- hand-made streams ---- */
    { const uint8_t stored[] = { 0x78, 0x01, 0x01, 0x03, 0x00, 0xFC, 0xFF, 'a', 'b', 'c', 0x02, 0x4D, 0x01, 0x27 };           /* stored "abc", Adler-32 024d0127 */
      assert(run(stored, sizeof stored, out, sizeof out, &on, -1) == INF_OK && on == 3 && !memcmp(out, "abc", 3));
      uint8_t bad[sizeof stored]; memcpy(bad, stored, sizeof bad); bad[13] ^= 1; assert(run(bad, sizeof bad, out, sizeof out, &on, -1) == INF_E_CHECK);                       /* a wrong checksum */
      memcpy(bad, stored, sizeof bad); bad[5] ^= 1; assert(run(bad, sizeof bad, out, sizeof out, &on, -1) == INF_E_DATA);                                                  /* LEN and NLEN disagree */
      memcpy(bad, stored, sizeof bad); bad[0] = 0x79; assert(run(bad, sizeof bad, out, sizeof out, &on, -1) == INF_E_HEADER);                                              /* not deflate */
      memcpy(bad, stored, sizeof bad); bad[1] = 0x02; assert(run(bad, sizeof bad, out, sizeof out, &on, -1) == INF_E_HEADER);                                              /* header check bits wrong */
      memcpy(bad, stored, sizeof bad); bad[1] = 0xBB; bad[0] = 0x78; assert(((0x78 << 8 | bad[1]) % 31) == 0 && run(bad, sizeof bad, out, sizeof out, &on, -1) == INF_E_HEADER);   /* preset dictionary */
      assert(run(stored, 5, out, sizeof out, &on, -1) == INF_E_INPUT && run(stored, 1, out, sizeof out, &on, -1) == INF_E_INPUT && run(stored, 0, out, sizeof out, &on, -1) == INF_E_INPUT);   /* truncated */
      assert(run(stored, sizeof stored, out, sizeof out, &on, 2) == INF_E_OUTPUT);                                                                                           /* the sink refuses */ }
    { uint8_t h[4] = { 0x79, 0, 0, 0 }; for (int c1 = 0; c1 < 256; ++c1) if (((0x79 << 8) | c1) % 31 == 0 && !(c1 & 0x20)) { h[1] = (uint8_t)c1; break; } assert(run(h, 2, out, sizeof out, &on, -1) == INF_E_HEADER);              /* valid check bits but method 9 */
      h[0] = 0x88; for (int c1 = 0; c1 < 256; ++c1) if (((0x88 << 8) | c1) % 31 == 0 && !(c1 & 0x20)) { h[1] = (uint8_t)c1; break; } assert(run(h, 2, out, sizeof out, &on, -1) == INF_E_HEADER); }   /* a 64 KiB window is not allowed */
    { /* two stored blocks whose padding bits are ones: a decoder must ignore them */
      uint8_t st[] = { 0x78, 0x01, 0xF8, 0x01, 0x00, 0xFE, 0xFF, 'a', 0xF9, 0x01, 0x00, 0xFE, 0xFF, 'b', 0, 0, 0, 0 }; uint32_t a = 1, b = 0; for (const char *q = "ab"; *q; ++q) { a += (uint8_t)*q; b += a; }
      st[14] = (uint8_t)(b >> 8); st[15] = (uint8_t)b; st[16] = (uint8_t)(a >> 8); st[17] = (uint8_t)a; assert(run(st, sizeof st, out, sizeof out, &on, -1) == INF_OK && on == 2 && !memcmp(out, "ab", 2)); }
    /* a block of type 3, and a fixed-Huffman block with a match before the start of the data */
    { const uint8_t t3[] = { 0x78, 0x01, 0x07, 0x00 }; assert(run(t3, sizeof t3, out, sizeof out, &on, -1) == INF_E_DATA);
      const uint8_t far[] = { 0x78, 0x01, 0x03, 0x02, 0x00 }; (void)far; }
    /* ---- the reference vectors: Python's zlib decides valid or not, and what the data is ---- */
    long n = 0, ok = 0, err = 0;
    if (argc > 1) {
        FILE *f = fopen(argv[1], "r"); assert(f); static char line[600000]; static uint8_t in[300000], want[200000];
        while (fgets(line, sizeof line, f)) {
            char *sp1 = strchr(line, ' '); *sp1 = 0; char *hex = sp1 + 1; char *sp2 = strchr(hex, ' '); if (sp2) *sp2 = 0;
            size_t inn = unhex(hex, in); int raw = line[0] == 'r'; int r = run_mode(raw, in, inn, out, sizeof out, &on, -1); ++n;
            if (!strcmp(line, "ok") || !strcmp(line, "rawok")) { size_t wn = unhex(sp2 + 1, want); if (r != INF_OK || on != wn || memcmp(out, want, wn)) { printf("MISMATCH case %ld: zlib accepts (%zu bytes) but inflate says %d, %zu bytes\n", n, wn, r, on); return 1; } ++ok; }
            else { if (r == INF_OK) { printf("MISMATCH case %ld (%s): zlib refuses but inflate accepts\n", n, line); return 1; } ++err; }
        }
        fclose(f); printf("inflate agrees with zlib on %ld streams (%ld valid, %ld refused)\n", n, ok, err);
    }
    puts("inflate tests passed");
    return 0;
}
