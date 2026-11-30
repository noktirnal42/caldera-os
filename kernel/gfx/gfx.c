#include "gfx.h"
#include "font5x7.h"

uint32_t caldera_gfx_pixel(const caldera_surface *s, uint32_t rgb) {
    rgb &= 0xFFFFFF;
    return s->bgr ? ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF) : rgb;
}
static int valid(const caldera_surface *s) { return s && s->px && s->width && s->height && s->stride >= s->width; }

/* Clip the box to the surface; returns 0 if nothing is left. Arithmetic is done in 64 bits so extreme inputs cannot overflow. */
static int clip(const caldera_surface *s, int x, int y, int w, int h, int *x0, int *y0, int *x1, int *y1) {
    if (!valid(s) || w <= 0 || h <= 0) return 0;
    int64_t ax = x, ay = y, bx = (int64_t)x + w, by = (int64_t)y + h;
    if (ax < 0) ax = 0;
    if (ay < 0) ay = 0;
    if (bx > (int64_t)s->width) bx = s->width;
    if (by > (int64_t)s->height) by = s->height;
    if (ax >= bx || ay >= by) return 0;
    *x0 = (int)ax; *y0 = (int)ay; *x1 = (int)bx; *y1 = (int)by;
    return 1;
}
void caldera_gfx_fill(const caldera_surface *s, int x, int y, int w, int h, uint32_t rgb) {
    int x0, y0, x1, y1;
    if (!clip(s, x, y, w, h, &x0, &y0, &x1, &y1)) return;
    uint32_t p = caldera_gfx_pixel(s, rgb);
    for (int j = y0; j < y1; ++j) { volatile uint32_t *row = s->px + (size_t)j * s->stride; for (int i = x0; i < x1; ++i) row[i] = p; }
}
void caldera_gfx_blend(const caldera_surface *s, int x, int y, int w, int h, uint32_t rgb, unsigned alpha) {
    int x0, y0, x1, y1;
    if (!clip(s, x, y, w, h, &x0, &y0, &x1, &y1)) return;
    if (alpha > 255) alpha = 255;
    uint32_t src = caldera_gfx_pixel(s, rgb);
    for (int j = y0; j < y1; ++j) {
        volatile uint32_t *row = s->px + (size_t)j * s->stride;
        for (int i = x0; i < x1; ++i) {
            uint32_t d = row[i], o = 0;
            for (int sh = 0; sh < 24; sh += 8) { uint32_t a = (src >> sh) & 255, b = (d >> sh) & 255; o |= ((a * alpha + b * (255 - alpha) + 127) / 255) << sh; }
            row[i] = o;
        }
    }
}
void caldera_gfx_hline(const caldera_surface *s, int x, int y, int w, uint32_t rgb) { caldera_gfx_fill(s, x, y, w, 1, rgb); }
void caldera_gfx_vline(const caldera_surface *s, int x, int y, int h, uint32_t rgb) { caldera_gfx_fill(s, x, y, 1, h, rgb); }
void caldera_gfx_rect(const caldera_surface *s, int x, int y, int w, int h, int t, uint32_t rgb) {
    if (w <= 0 || h <= 0 || t <= 0) return;
    if (t * 2 > w || t * 2 > h) { caldera_gfx_fill(s, x, y, w, h, rgb); return; }
    caldera_gfx_fill(s, x, y, w, t, rgb); caldera_gfx_fill(s, x, y + h - t, w, t, rgb);
    caldera_gfx_fill(s, x, y + t, t, h - 2 * t, rgb); caldera_gfx_fill(s, x + w - t, y + t, t, h - 2 * t, rgb);
}

/* Angle test without trigonometry: is (dx, dy) (y up) inside the arc from `from` to `to` degrees (counter-clockwise)? Uses an integer octant-free
 * approximation: compares the vector against the two boundary directions via a lookup of sin/cos scaled by 1024 every 5 degrees. */
static int sin_deg(int deg) {                                                         /* sin(deg) * 1024, any integer degrees, 5-degree resolution with linear steps */
    deg %= 360; if (deg < 0) deg += 360;
    int neg = 0;
    if (deg >= 180) { deg -= 180; neg = 1; }
    if (deg > 90) deg = 180 - deg;
    static const int16_t t[19] = { 0, 89, 178, 265, 350, 433, 512, 587, 658, 724, 784, 838, 886, 926, 960, 985, 1004, 1017, 1024 };   /* sin(5k deg) * 1024 */
    int k = deg / 5, r = deg % 5;
    int v = t[k] + (k < 18 ? (t[k + 1] - t[k]) * r / 5 : 0);
    return neg ? -v : v;
}
static int cos_deg(int deg) { return sin_deg(deg + 90); }
static int in_arc(int dx, int dy, int from, int to) {                                   /* dy is up */
    from %= 360; if (from < 0) from += 360; to %= 360; if (to < 0) to += 360;
    if (from == to) return 0;
    /* angle of (dx,dy) compared by cross products against the boundary vectors */
    int64_t fx = cos_deg(from), fy = sin_deg(from), tx = cos_deg(to), ty = sin_deg(to);
    int64_t cross_f = fx * dy - fy * dx;                                                 /* >0: the point is counter-clockwise of `from` */
    int64_t cross_t = tx * dy - ty * dx;                                                 /* >0: counter-clockwise of `to` */
    int64_t span = fx * ty - fy * tx;                                                    /* >0: the arc is less than 180 degrees */
    if (span > 0) return cross_f >= 0 && cross_t <= 0;
    if (span < 0) return cross_f >= 0 || cross_t <= 0;
    return cross_f >= 0;                                                                 /* exactly 180 degrees */
}
void caldera_gfx_ring(const caldera_surface *s, int cx, int cy, int ri, int ro, int gap_from, int gap_to, uint32_t rgb) {
    if (!valid(s) || ro <= 0 || ri < 0 || ri >= ro) return;
    int64_t r2o = (int64_t)ro * ro, r2i = (int64_t)ri * ri;
    uint32_t p = caldera_gfx_pixel(s, rgb);
    for (int dy = -ro; dy <= ro; ++dy) {
        int64_t y = (int64_t)cy + dy;
        if (y < 0 || y >= (int64_t)s->height) continue;
        for (int dx = -ro; dx <= ro; ++dx) {
            int64_t x = (int64_t)cx + dx;
            if (x < 0 || x >= (int64_t)s->width) continue;
            int64_t d2 = (int64_t)dx * dx + (int64_t)dy * dy;
            if (d2 > r2o || d2 < r2i) continue;
            if (gap_from != gap_to && in_arc(dx, -dy, gap_from, gap_to)) continue;
            s->px[(size_t)y * s->stride + (size_t)x] = p;
        }
    }
}
void caldera_gfx_disc(const caldera_surface *s, int cx, int cy, int r, uint32_t rgb) { caldera_gfx_ring(s, cx, cy, 0, r, 0, 0, rgb); }

int caldera_gfx_text_width(const char *t, unsigned scale, int tracking) {
    int n = 0; if (!t) return 0;
    while (t[n]) ++n;
    return n ? n * (6 * (int)scale + tracking) - tracking : 0;
}
int caldera_gfx_text(const caldera_surface *s, int x, int y, const char *t, unsigned scale, int tracking, uint32_t rgb) {
    if (!t || scale == 0 || scale > 16) return x;
    for (; *t; ++t) {
        unsigned char ch = (unsigned char)*t;
        if (ch < 32 || ch > 126) ch = '?';
        const uint8_t *g = CALDERA_FONT[ch - 32];
        for (int row = 0; row < CALDERA_FONT_H; ++row)
            for (int col = 0; col < CALDERA_FONT_W; ++col)
                if (g[row] & (1u << (CALDERA_FONT_W - 1 - col))) caldera_gfx_fill(s, x + col * (int)scale, y + row * (int)scale, (int)scale, (int)scale, rgb);
        x += 6 * (int)scale + tracking;
    }
    return x;
}
