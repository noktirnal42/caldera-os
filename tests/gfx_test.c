#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/gfx/gfx.h"

#define CANARY 0xDEADBEEFu
#define GUARD 4096
static uint32_t *mem;
static caldera_surface make(uint32_t w, uint32_t h, uint32_t stride, int bgr) {
    free(mem);
    size_t words = (size_t)stride * h + 2 * GUARD;
    mem = malloc(words * 4);
    for (size_t i = 0; i < words; ++i) mem[i] = CANARY;
    caldera_surface s = { mem + GUARD, w, h, stride, bgr };
    for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) s.px[(size_t)y * stride + x] = 0;      /* the visible area starts black; the padding between rows keeps its canary */
    return s;
}
static void check_guards(const caldera_surface *s) {
    for (int i = 0; i < GUARD; ++i) assert(mem[i] == CANARY);
    size_t end = GUARD + (size_t)s->stride * s->height;
    for (size_t i = end; i < end + GUARD; ++i) assert(mem[i] == CANARY);
    for (uint32_t y = 0; y < s->height; ++y) for (uint32_t x = s->width; x < s->stride; ++x) assert(s->px[(size_t)y * s->stride + x] == CANARY);   /* row padding untouched */
}
static void ppm(const caldera_surface *s, const char *path) {
    FILE *f = fopen(path, "wb"); fprintf(f, "P6\n%u %u\n255\n", s->width, s->height);
    for (uint32_t y = 0; y < s->height; ++y) for (uint32_t x = 0; x < s->width; ++x) { uint32_t p = s->px[(size_t)y * s->stride + x]; uint8_t c[3]; if (s->bgr) { c[0] = (uint8_t)p; c[1] = (uint8_t)(p >> 8); c[2] = (uint8_t)(p >> 16); } else { c[0] = (uint8_t)(p >> 16); c[1] = (uint8_t)(p >> 8); c[2] = (uint8_t)p; } fwrite(c, 1, 3, f); }
    fclose(f);
}
static uint32_t at(const caldera_surface *s, int x, int y) { return s->px[(size_t)y * s->stride + (size_t)x]; }

int main(int argc, char **argv) {
    /* pixel order */
    { caldera_surface a = make(8, 8, 8, 0), b = make(8, 8, 8, 1); (void)a; assert(caldera_gfx_pixel(&a, 0xFF6A2A) == 0xFF6A2Au && caldera_gfx_pixel(&b, 0xFF6A2A) == 0x2A6AFFu); }
    /* fill, clipping on every side and for absurd values; guards never touched */
    { caldera_surface s = make(40, 30, 48, 0);
      caldera_gfx_fill(&s, 5, 6, 10, 8, 0x112233); assert(at(&s, 5, 6) == 0x112233 && at(&s, 14, 13) == 0x112233 && at(&s, 15, 13) == 0 && at(&s, 14, 14) == 0 && at(&s, 4, 6) == 0);
      caldera_gfx_fill(&s, -5, -5, 8, 8, 0xAAAAAA); assert(at(&s, 0, 0) == 0xAAAAAA && at(&s, 2, 2) == 0xAAAAAA && at(&s, 3, 3) == 0);
      caldera_gfx_fill(&s, 35, 25, 100, 100, 0xBBBBBB); assert(at(&s, 39, 29) == 0xBBBBBB);
      caldera_gfx_fill(&s, 0x7FFFFFFF, 0, 5, 5, 1); caldera_gfx_fill(&s, -0x7FFFFFFF, 0, 5, 5, 1); caldera_gfx_fill(&s, 0, 0, 0x7FFFFFFF, 0x7FFFFFFF, 0x010203); assert(at(&s, 39, 29) == 0x010203);
      caldera_gfx_fill(&s, 0, 0, -5, 5, 9); caldera_gfx_fill(&s, 0, 0, 5, 0, 9); assert(at(&s, 0, 0) == 0x010203);
      check_guards(&s);
      caldera_surface bad = s; bad.px = 0; caldera_gfx_fill(&bad, 0, 0, 5, 5, 1); bad = s; bad.stride = 3; caldera_gfx_fill(&bad, 0, 0, 5, 5, 1); caldera_gfx_fill(0, 0, 0, 5, 5, 1); check_guards(&s); }
    /* blend: exact endpoints and midpoint */
    { caldera_surface s = make(4, 4, 4, 0); caldera_gfx_fill(&s, 0, 0, 4, 4, 0x000000); caldera_gfx_blend(&s, 0, 0, 4, 4, 0xFF8040, 255); assert(at(&s, 1, 1) == 0xFF8040);
      caldera_gfx_fill(&s, 0, 0, 4, 4, 0x000000); caldera_gfx_blend(&s, 0, 0, 4, 4, 0xFF8040, 0); assert(at(&s, 1, 1) == 0);
      caldera_gfx_fill(&s, 0, 0, 4, 4, 0x000000); caldera_gfx_blend(&s, 0, 0, 4, 4, 0xFF0000, 128); assert(((at(&s, 0, 0) >> 16) & 255) == 128); caldera_gfx_blend(&s, 0, 0, 4, 4, 0, 9999); assert(at(&s, 0, 0) == 0); check_guards(&s); }
    /* rect outline: corners and interior */
    { caldera_surface s = make(30, 20, 30, 0); caldera_gfx_rect(&s, 2, 2, 20, 10, 2, 0xFFFFFF);
      assert(at(&s, 2, 2) == 0xFFFFFF && at(&s, 21, 11) == 0xFFFFFF && at(&s, 3, 5) == 0xFFFFFF && at(&s, 10, 6) == 0 && at(&s, 22, 5) == 0 && at(&s, 10, 3) == 0xFFFFFF);
      caldera_gfx_rect(&s, 0, 0, 4, 4, 5, 0x123456); assert(at(&s, 1, 1) == 0x123456); check_guards(&s); }
    /* disc and ring: centre, edge, hole, gap */
    { caldera_surface s = make(101, 101, 101, 0); caldera_gfx_disc(&s, 50, 50, 20, 0xFF0000);
      assert(at(&s, 50, 50) == 0xFF0000 && at(&s, 70, 50) == 0xFF0000 && at(&s, 71, 50) == 0 && at(&s, 50, 30) == 0xFF0000 && at(&s, 50, 29) == 0 && at(&s, 66, 66) == 0);
      int n = 0; for (int y = 0; y < 101; ++y) for (int x = 0; x < 101; ++x) n += at(&s, x, y) != 0; assert(n > 1200 && n < 1300);          /* about pi*20^2 = 1257 */
      caldera_gfx_fill(&s, 0, 0, 101, 101, 0);
      caldera_gfx_ring(&s, 50, 50, 30, 40, 80, 100, 0x00FF00);                                                                              /* gap straddles north (90 degrees) */
      assert(at(&s, 85, 50) == 0x00FF00 && at(&s, 50, 85) == 0x00FF00 && at(&s, 15, 50) == 0x00FF00 && at(&s, 50, 50) == 0 && at(&s, 50, 15) == 0 && at(&s, 50, 11) == 0 && at(&s, 50, 89) == 0x00FF00);
      caldera_gfx_fill(&s, 0, 0, 101, 101, 0); caldera_gfx_ring(&s, 50, 50, 30, 40, 270, 90, 0x00FF00);                                    /* the gap wraps through east (0): the right half is missing */
      assert(at(&s, 85, 50) == 0 && at(&s, 15, 50) == 0x00FF00);
      caldera_gfx_ring(&s, -1000, -1000, 5, 10, 0, 0, 1); caldera_gfx_ring(&s, 50, 50, 10, 5, 0, 0, 1); caldera_gfx_ring(&s, 50, 50, -3, 5, 0, 0, 1); caldera_gfx_disc(&s, 0x7FFFFFFF, 0x7FFFFFFF, 10, 1); caldera_gfx_disc(&s, 50, 50, 0, 1);
      check_guards(&s); }
    /* text: widths, glyph pixels, scaling, clipping, unprintables */
    { assert(caldera_gfx_text_width("", 1, 0) == 0 && caldera_gfx_text_width("A", 1, 0) == 6 && caldera_gfx_text_width("AB", 2, 3) == 12 + 3 + 12 && caldera_gfx_text_width(0, 1, 0) == 0);
      caldera_surface s = make(64, 32, 64, 0); int end = caldera_gfx_text(&s, 2, 2, "I", 1, 0, 0xFFFFFF); assert(end == 8);
      /* 'I' is .###. / ..#.. x5 / .###. : top row pixels at columns 1..3, centre column all the way down */
      assert(at(&s, 3, 2) == 0xFFFFFF && at(&s, 4, 2) == 0xFFFFFF && at(&s, 5, 2) == 0xFFFFFF && at(&s, 2, 2) == 0 && at(&s, 6, 2) == 0 && at(&s, 4, 5) == 0xFFFFFF && at(&s, 3, 5) == 0 && at(&s, 4, 8) == 0xFFFFFF && at(&s, 4, 9) == 0);
      caldera_gfx_fill(&s, 0, 0, 64, 32, 0); caldera_gfx_text(&s, 0, 0, "I", 3, 0, 0xFFFFFF); assert(at(&s, 3, 0) == 0xFFFFFF && at(&s, 5, 2) == 0xFFFFFF && at(&s, 2, 0) == 0 && at(&s, 11, 0) == 0xFFFFFF && at(&s, 12, 0) == 0);     /* 3x3 blocks */
      caldera_gfx_text(&s, -20, -5, "HELLO WORLD", 2, 1, 0xFFFFFF); caldera_gfx_text(&s, 50, 25, "clipped text", 3, 0, 0xFFFFFF); caldera_gfx_text(&s, 0x7FFFFFF0, 0, "x", 2, 0, 1); caldera_gfx_text(&s, 0, 0, "abc", 0, 0, 1); caldera_gfx_text(&s, 0, 0, "abc", 99, 0, 1); caldera_gfx_text(&s, 0, 0, 0, 1, 0, 1);
      caldera_gfx_text(&s, 0, 0, "\x01\xFF\x7F", 1, 0, 1);
      check_guards(&s);
      /* every printable glyph draws something, and distinct glyphs differ */
      uint32_t sig[95]; int ink[95];
      for (int c = 33; c < 127; ++c) { caldera_gfx_fill(&s, 0, 0, 64, 32, 0); char t[2] = { (char)c, 0 }; caldera_gfx_text(&s, 0, 0, t, 1, 0, 0xFFFFFF); uint32_t h = 2166136261u; int n = 0;
        for (int y = 0; y < 12; ++y) for (int x = 0; x < 6; ++x) { uint32_t p = at(&s, x, y); n += p != 0; h = (h ^ (p ? 1u : 0u)) * 16777619u; } sig[c - 32] = h; ink[c - 32] = n; assert(n > 0); }
      for (int a = 33; a < 127; ++a) for (int b = a + 1; b < 127; ++b) assert(sig[a - 32] != sig[b - 32] || (printf("glyphs %c and %c are identical\n", a, b), 0)); }
    /* fuzz: random calls with extreme values never touch memory outside the visible area */
    { caldera_surface s = make(37, 23, 41, 1); srand(11);
      for (int i = 0; i < 40000; ++i) {
          int a = rand() % 5 == 0 ? (int)(rand() * 7919u) : rand() % 120 - 40, b = rand() % 5 == 0 ? (int)(rand() * 104729u) : rand() % 80 - 30, c = rand() % 60 - 5, d = rand() % 60 - 5;
          switch (rand() % 8) { case 0: caldera_gfx_fill(&s, a, b, c, d, (uint32_t)rand()); break; case 1: caldera_gfx_blend(&s, a, b, c, d, (uint32_t)rand(), (unsigned)rand()); break;
              case 2: caldera_gfx_rect(&s, a, b, c, d, rand() % 6 - 1, 1); break; case 3: caldera_gfx_ring(&s, a, b, c, d, rand() % 800 - 200, rand() % 800 - 200, 5); break;
              case 4: caldera_gfx_disc(&s, a, b, c % 40, 7); break; case 5: caldera_gfx_text(&s, a, b, "Fuzz ~{}| ok?", (unsigned)(rand() % 4), rand() % 5 - 2, 3); break;
              case 6: caldera_gfx_hline(&s, a, b, c, 1); break; default: caldera_gfx_vline(&s, a, b, d, 1); }
      } check_guards(&s); }
    /* the desktop scene at two sizes: layout invariants, and images for a human to look at */
    { static const char *lines[] = { "Sample page text.", "Second line." };
      caldera_desktop_content c = { "Strata", lines, 2, "PREVIEW  ARM64", 0, 0, 0, 0, 0 };
      static const uint32_t sizes[2][2] = { { 640, 400 }, { 1024, 768 } };
      for (int k = 0; k < 2; ++k) {
          caldera_surface s = make(sizes[k][0], sizes[k][1], sizes[k][0] + 8, k);     /* the second size also exercises BGR and a padded stride */
          caldera_desktop_draw(&s, &c); check_guards(&s);
          assert(((at(&s, 1, 1) >> 16) & 255) < 0x30 && ((at(&s, 1, 1) >> 8) & 255) < 0x30 && (at(&s, 1, 1) & 255) < 0x30);   /* the top bar is dark */
          int ember = 0, fum = 0, mineral = 0; for (uint32_t y = 0; y < s.height; ++y) for (uint32_t x = 0; x < s.width; ++x) { uint32_t p = at(&s, (int)x, (int)y); ember += p == caldera_gfx_pixel(&s, CAL_EMBER); fum += p == caldera_gfx_pixel(&s, CAL_FUMAROLE); mineral += p == caldera_gfx_pixel(&s, CAL_MINERAL); }
          assert(ember > 300 && fum > 150 && mineral > 10);
          if (argc > 1) { char path[256]; snprintf(path, sizeof path, "%s/desktop-%u.ppm", argv[1], s.width); ppm(&s, path); }
      }
      caldera_surface tiny = make(100, 100, 100, 0); caldera_desktop_draw(&tiny, &c); assert(at(&tiny, 5, 5) == 0);                                            /* too small: refused, untouched */
      caldera_desktop_draw(&tiny, 0); caldera_desktop_draw(0, &c); }
    /* wallpaper: deterministic, clipped, mostly dark with a few warm fissures */
    { caldera_surface a = make(320, 200, 330, 0); caldera_gfx_wallpaper(&a, 0, 0, 320, 200, 5u); check_guards(&a);
      uint64_t hash = 1469598103934665603ull; long dark = 0, warm = 0, total = 320L * 200;
      for (int y = 0; y < 200; ++y) for (int x = 0; x < 320; ++x) { uint32_t p = at(&a, x, y); hash = (hash ^ p) * 1099511628211ull; uint32_t r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255; dark += (r + g + b) < 200; warm += r > 0x80 && r > g + 0x30 && r > b + 0x50; }
      assert(dark * 100 / total > 55 && warm > 20 && warm * 100 / total < 25);
      static uint32_t ref[200 * 320]; for (int y = 0; y < 200; ++y) for (int x = 0; x < 320; ++x) ref[y * 320 + x] = at(&a, x, y);                        /* make() frees the previous buffer */
      caldera_surface b = make(320, 200, 330, 0); caldera_gfx_wallpaper(&b, 0, 0, 320, 200, 5u);
      for (int y = 0; y < 200; ++y) for (int x = 0; x < 320; ++x) assert(ref[y * 320 + x] == at(&b, x, y));                                          /* same seed, same picture */
      caldera_gfx_wallpaper(&b, 0, 0, 320, 200, 6u); int diff = 0; for (int y = 0; y < 200; ++y) for (int x = 0; x < 320; ++x) diff += ref[y * 320 + x] != at(&b, x, y); assert(diff > 1000);    /* another seed differs */
      (void)hash;
      caldera_surface c2 = make(37, 23, 41, 1); srand(5); for (int i = 0; i < 2000; ++i) caldera_gfx_wallpaper(&c2, rand() % 90 - 30, rand() % 60 - 20, rand() % 90 - 5, rand() % 60 - 5, (uint32_t)rand());
      caldera_gfx_wallpaper(&c2, 0x7FFFFFF0, 0, 100, 100, 1); caldera_gfx_wallpaper(&c2, -0x7FFFFFF0, 0, 100, 100, 1); caldera_gfx_wallpaper(&c2, 0, 0, 0x7FFFFFFF, 0x7FFFFFFF, 1); caldera_gfx_wallpaper(0, 0, 0, 1, 1, 1);
      check_guards(&c2); }
    puts("gfx tests passed");
    return 0;
}
