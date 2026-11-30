#include "gfx.h"
/* The "geothermal layers" wallpaper from the moodboard (docs/design/caldera-moodboard.png): a dark basalt field of layered terrain with thin
 * ember fissures where the ridged noise runs close to zero, and a faint warm haze toward the bottom. Integer value noise only, deterministic for
 * a given seed, computed at half resolution (each sample fills 2x2 pixels) so it stays cheap on an uncached framebuffer. */
static uint32_t hash2(int32_t x, int32_t y, uint32_t seed) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
/* Smooth value noise in 0..65535 at fixed-point coordinates (16.8). */
static int32_t vnoise(int32_t fx, int32_t fy, uint32_t seed) {
    int32_t ix = fx >> 8, iy = fy >> 8, tx = fx & 255, ty = fy & 255;
    tx = tx * tx * (3 * 256 - 2 * tx) >> 16; ty = ty * ty * (3 * 256 - 2 * ty) >> 16;              /* smoothstep, 0..256 */
    int32_t a = (int32_t)(hash2(ix, iy, seed) & 0xFFFF), b = (int32_t)(hash2(ix + 1, iy, seed) & 0xFFFF);
    int32_t c = (int32_t)(hash2(ix, iy + 1, seed) & 0xFFFF), d = (int32_t)(hash2(ix + 1, iy + 1, seed) & 0xFFFF);
    int32_t top = a + ((b - a) * tx >> 8), bot = c + ((d - c) * tx >> 8);
    return top + ((bot - top) * ty >> 8);
}
static int32_t fbm(int32_t x, int32_t y, uint32_t seed) {                                          /* 3 octaves, 0..65535 */
    return (vnoise(x, y, seed) * 4 + vnoise(x * 2, y * 2, seed + 1) * 2 + vnoise(x * 4, y * 4, seed + 2)) / 7;
}
static uint32_t mix(uint32_t a, uint32_t b, int32_t t256) {                                         /* t in 0..256 */
    if (t256 < 0) t256 = 0; if (t256 > 256) t256 = 256;
    uint32_t r = 0;
    for (int sh = 16; sh >= 0; sh -= 8) { int32_t x = (int32_t)((a >> sh) & 255), y = (int32_t)((b >> sh) & 255); r |= (uint32_t)(x + ((y - x) * t256 >> 8)) << sh; }
    return r;
}
void caldera_gfx_wallpaper(const caldera_surface *s, int x0, int y0, int w, int h, uint32_t seed) {
    if (!s || !s->px || w <= 0 || h <= 0) return;
    int ax = x0 < 0 ? 0 : x0, ay = y0 < 0 ? 0 : y0;
    int bx = (int64_t)x0 + w > (int64_t)s->width ? (int)s->width : x0 + w, by = (int64_t)y0 + h > (int64_t)s->height ? (int)s->height : y0 + h;
    if (ax >= bx || ay >= by) return;
    int scale = (int)(s->height * 3 / 4); if (scale < 90) scale = 90;                                    /* terrain feature size in pixels */
    for (int y = ay & ~1; y < by; y += 2) {
        for (int x = ax & ~1; x < bx; x += 2) {
            int32_t nx = (int32_t)((int64_t)x * 256 * 3 / scale), ny = (int32_t)((int64_t)y * 256 * 3 / scale);
            int32_t base = fbm(nx, ny, seed);                                                         /* broad terrain */
            int32_t warp = fbm(nx + 5000, ny + 3100, seed + 7);
            int32_t ridge = (vnoise(nx + (warp >> 4), ny + (warp >> 5), seed + 3) * 3 + vnoise(nx * 2 + (warp >> 5), ny * 2 + (warp >> 6), seed + 4)) >> 2;                 /* where it crosses the middle, a fissure opens */
            int32_t d = ridge - 32768; if (d < 0) d = -d;                                             /* 0 on the fissure */
            int32_t vert = (int32_t)((int64_t)y * 256 / (int32_t)s->height);                          /* 0 at the top, 256 at the bottom: more heat toward the bottom */
            uint32_t rock = mix(0x0B0C0Du, 0x2A2522u, base >> 8);                                     /* obsidian to warm basalt */
            int32_t core_w = 380 + vert * 2, halo_w = 3600 + vert * 8;                                 /* a narrow bright fissure inside a wide dim glow; both widen toward the bottom */
            if (d < halo_w) {
                int32_t glow = (halo_w - d) * 256 / halo_w;                                            /* 256 at the fissure */
                rock = mix(rock, 0x7A2E12u, glow * glow / 256 * (30 + vert / 3) / 256);                /* soft ember haze, quadratic falloff */
                if (d < core_w) {
                    int32_t heat = (core_w - d) * 256 / core_w;
                    uint32_t core = mix(CAL_EMBER, CAL_MAGMA, heat > 180 ? (heat - 180) * 3 : 0);
                    rock = mix(rock, core, heat * (70 + vert / 2) / 256);                              /* dimmer near the top so the bar and windows stay readable */
                }
            }
            rock = mix(rock, 0x3A1C10u, vert / 5);                                                    /* warm haze */
            /* The smoldering horizon of the moodboard: heat gathers under the top bar and thins out over the first third of the screen, broken
             * into drifting clouds by the terrain noise, with the fissures glowing brighter inside it. */
            int32_t sky = 256 - vert * 3;
            if (sky > 0) {
                int32_t cloud = fbm(nx / 2 + 9000, ny / 2 + 7000, seed + 11) >> 8;                       /* 0..255, broad slow shapes */
                int32_t amt = sky * sky / 256 * (60 + cloud * 3 / 4) / 256;                              /* quadratic fade, 0..~60% at the very top */
                rock = mix(rock, 0x8A3A14u, amt * 140 / 256);
                if (d < halo_w) rock = mix(rock, CAL_EMBER, amt * (halo_w - d) / halo_w * 90 / 256);   /* the fissures catch the heat */
            }
            caldera_gfx_fill(s, x, y, 2, 2, rock);
        }
    }
}
