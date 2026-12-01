#include "libc.h"
#include "gui.h"
#include "pngr.h"
#include "input_core.h"
/* view [PATH]: the image viewer. Opens a PNG (default /SNAP.PNG) in a window sized to the picture, shrunk by a whole-number factor (box average) when it is larger than 760 x 540. Left and Right
 * step through the other .PNG files in the same folder; Esc or the close box quit. The file is decoded as a stream (constant memory), so a large screenshot works. Damaged or unsupported files are
 * reported in the window, never crashed on. Logs "view: ..." lines for the test harness. Not done: zoom, pan, other formats (JPEG, BMP, GIF), thumbnails. */
#define MAXW 760
#define MAXH 540
static int win = -1;
static uint32_t *pix;
static caldera_surface s = { 0, 0, 0, 0, 0 };
static char dir[96], names[64][16]; static int nnames, cur;
static char path[128];
/* decoding state */
static int fd = -1;
static uint32_t scale, outw, outh, srcw, srch;
static uint32_t acc[MAXW][3];
static int read_cb(void *ctx, void *buf, uint32_t n) { (void)ctx; int64_t r = sys_read(fd, buf, n); return r < 0 ? -1 : (int)r; }
static void set_window(uint32_t w, uint32_t h) {
    if (w < 16) w = 16; if (h < 16) h = 16;
    if (win < 0) { win = (int)sys_window(CALDERA_WIN_CREATE, w, h, (uint64_t)"VIEWER"); if (win <= 0) { printf("view: could not open a window (error %d)\n", win); win = -1; return; } }
    else if (sys_window(CALDERA_WIN_RESIZE, (uint64_t)win, w, h) != 0) { printf("view: could not resize the window\n"); return; }
    int64_t m = sys_window(CALDERA_WIN_MAP, (uint64_t)win, 0, 0); if (m <= 0) { printf("view: could not map the picture\n"); return; }
    pix = (uint32_t *)(uintptr_t)m; s.px = pix; s.width = w; s.height = h; s.stride = w;
    for (uint32_t i = 0; i < w * h; ++i) pix[i] = 0x0E1012u;
}
static int start_cb(void *u, uint32_t w, uint32_t h) {
    (void)u; srcw = w; srch = h; scale = 1; while (w / scale > MAXW || h / scale > MAXH) ++scale;
    outw = w / scale; outh = h / scale; if (!outw) outw = 1; if (!outh) outh = 1;
    set_window(outw, outh); return win < 0;
}
static int row_cb(void *u, uint32_t y, const uint32_t *rgb) {
    (void)u;
    if (scale == 1) { for (uint32_t x = 0; x < outw; ++x) pix[y * outw + x] = rgb[x] & 0xFFFFFFu; if ((y & 31) == 31) sys_window(CALDERA_WIN_PRESENT, (uint64_t)win, 0, 0); return 0; }
    uint32_t by = y / scale; if (by >= outh) return 0;
    if (y % scale == 0) for (uint32_t x = 0; x < outw; ++x) acc[x][0] = acc[x][1] = acc[x][2] = 0;
    for (uint32_t x = 0; x < outw * scale; ++x) { uint32_t o = x / scale, v = rgb[x]; acc[o][0] += v >> 16 & 255; acc[o][1] += v >> 8 & 255; acc[o][2] += v & 255; }
    if (y % scale == scale - 1) { uint32_t d = scale * scale; for (uint32_t x = 0; x < outw; ++x) pix[by * outw + x] = (acc[x][0] / d) << 16 | (acc[x][1] / d) << 8 | (acc[x][2] / d); if ((by & 15) == 15) sys_window(CALDERA_WIN_PRESENT, (uint64_t)win, 0, 0); }
    return 0;
}
static void show_error(const char *name, int err) {
    set_window(320, 90); caldera_gfx_fill(&s, 0, 0, 320, 90, 0x0E1012u);
    caldera_gfx_text(&s, 12, 16, name, 1, 0, CAL_FUMAROLE); caldera_gfx_text(&s, 12, 40, png_error_text(err), 1, 0, CAL_EMBER); caldera_gfx_text(&s, 12, 66, "LEFT AND RIGHT SHOW OTHER IMAGES", 1, 0, CAL_ASH);
    sys_window(CALDERA_WIN_PRESENT, (uint64_t)win, 0, 0);
}
static void open_image(void) {
    png_src src = { read_cb, 0, 0x0E1012u, start_cb, row_cb, 0 };
    fd = (int)sys_open(path, CALDERA_O_RDONLY);
    if (fd < 0) { printf("view: cannot open %s (error %d)\n", path, fd); show_error(path, PNG_E_SIGNATURE); return; }
    scale = 1; int r = png_decode(&src); sys_close(fd);
    const char *base = path; for (const char *q = path; *q; ++q) if (*q == '/') base = q + 1;
    if (r != PNG_OK) { printf("view: error %s: %s\n", base, png_error_text(r)); if (win >= 0 && r != PNG_E_ABORT) show_error(base, r); return; }
    sys_window(CALDERA_WIN_PRESENT, (uint64_t)win, 0, 0);
    printf("view: opened %s (%ux%u, scale %u)\n", base, srcw, srch, scale);
}
static void scan_dir(void) {
    int i = (int)strlen(path); while (i > 0 && path[i - 1] != '/') --i;
    memcpy(dir, path, (size_t)i); dir[i] = 0; if (i > 1) dir[i - 1] = 0; if (!dir[0]) { dir[0] = '/'; dir[1] = 0; }
    const char *base = path + i; nnames = 0; cur = 0;
    int64_t d = sys_open(dir, CALDERA_O_RDONLY | CALDERA_O_DIRECTORY); if (d < 0) return;
    caldera_user_dirent e;
    while (sys_readdir((int)d, &e) == 1 && nnames < 64) {
        size_t l = strlen(e.name); if (e.is_dir || l < 5 || l >= 16) continue;
        const char *x = e.name + l - 4; if (x[0] != '.' || (x[1] | 32) != 'p' || (x[2] | 32) != 'n' || (x[3] | 32) != 'g') continue;
        int k = nnames++; memcpy(names[k], e.name, l + 1);
        while (k > 0 && strcmp(names[k - 1], names[k]) > 0) { char t[16]; memcpy(t, names[k], 16); memcpy(names[k], names[k - 1], 16); memcpy(names[k - 1], t, 16); --k; }
    }
    sys_close((int)d);
    for (int k = 0; k < nnames; ++k) if (!strcmp(names[k], base)) cur = k;
}
static void step(int delta) {
    if (nnames < 2) return;
    cur = (cur + delta + nnames) % nnames;
    size_t n = strlen(dir); memcpy(path, dir, n); if (n > 1) path[n++] = '/'; memcpy(path + n, names[cur], strlen(names[cur]) + 1);
    open_image();
}
int main(int argc, char **argv) {
    if (argc > 1 && strlen(argv[1]) < sizeof path) memcpy(path, argv[1], strlen(argv[1]) + 1); else memcpy(path, "/SNAP.PNG", 10);
    scan_dir(); open_image();
    if (win < 0) { printf("view: no window\n"); return 1; }
    printf("view: window %d open, %d images in the folder\n", win, nnames);
    for (;;) {
        caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)win, (uint64_t)&e, 300)) == 1) {
            if (e.kind == CALDERA_WINEV_CLOSE) { printf("view: close requested\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)win, 0, 0); return 0; }
            if (e.kind == CALDERA_WINEV_KEY) { int k = e.button_or_key; if (k == INPUT_KEY_RIGHT) step(1); else if (k == INPUT_KEY_LEFT) step(-1); else if (k == 27 || k == 'q') { printf("view: quit\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)win, 0, 0); return 0; } }
        }
        if (r < 0) { printf("view: window closed, exiting\n"); return 0; }
    }
}
