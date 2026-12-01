#include "libc.h"
#include "gfx/gfx.h"
/* gdemo: a desktop program running in user space. It opens a window through the window syscall, draws its own picture with the 2D library (kernel/gfx/gfx.c,
 * linked into the program), and reacts to the pointer and keyboard events the compositor sends it: a button that counts clicks and a text box.
 * It reports what it does on the console ("gdemo: ...") so the test harness can check it. Exits when its window is closed. */
#define MAXW 400
#define MAXH 300
static uint32_t *pix;                                  /* the window's picture, mapped into this program by the kernel: drawing here shows on screen, nothing is copied */
static int cw = 320, ch = 200;
static caldera_surface s = { 0, 320, 200, 320, 0 };
static int clicks, pressed, hover, len;
static char text[40];
static const int BX = 20, BY = 52, BW = 130, BH = 32, TX = 20, TY = 120, TH = 26;
static void num(char *out, int v) { char t[12]; int n = 0; if (v == 0) t[n++] = '0'; while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; } for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i]; out[n] = 0; }
static void draw(void) {
    int TW = cw - 40;
    s.px = pix; s.width = (uint32_t)cw; s.height = (uint32_t)ch; s.stride = (uint32_t)cw;
    caldera_gfx_fill(&s, 0, 0, cw, ch, 0x0E1012u);
    caldera_gfx_text(&s, 20, 16, "HELLO FROM A USER PROGRAM", 1, 1, CAL_FUMAROLE);
    caldera_gfx_text(&s, 20, 30, "THIS WINDOW IS DRAWN BY GDEMO.ELF", 1, 0, CAL_ASH);
    caldera_gfx_fill(&s, BX, BY, BW, BH, pressed ? 0xB84A1Au : hover ? 0x3A3F42u : 0x25292Bu);
    caldera_gfx_rect(&s, BX, BY, BW, BH, 1, CAL_EMBER);
    caldera_gfx_text(&s, BX + 14, BY + 12, "CLICK ME", 1, 2, CAL_FUMAROLE);
    char n[16]; num(n, clicks); caldera_gfx_text(&s, BX + BW + 16, BY + 12, "CLICKS:", 1, 1, CAL_ASH); caldera_gfx_text(&s, BX + BW + 70, BY + 12, n, 1, 1, CAL_MAGMA);
    caldera_gfx_text(&s, TX, TY - 12, "TYPE HERE", 1, 1, CAL_ASH);
    caldera_gfx_fill(&s, TX, TY, TW, TH, 0x16191Bu); caldera_gfx_rect(&s, TX, TY, TW, TH, 1, 0x3A3F42u);
    int tx = caldera_gfx_text(&s, TX + 6, TY + 9, text, 1, 0, CAL_FUMAROLE);
    caldera_gfx_fill(&s, tx + 1, TY + 6, 5, 11, CAL_EMBER);
}
static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
int main(void) {
    int64_t id = sys_window(CALDERA_WIN_CREATE, 320, 200, (uint64_t)"GDEMO");
    if (id <= 0) { printf("gdemo: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t m = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0);
    if (m <= 0) { printf("gdemo: could not map the window picture (error %d)\n", (int)m); return 1; }
    pix = (uint32_t *)(uintptr_t)m;
    printf("gdemo: window %d open, picture mapped at %x\n", (int)id, (unsigned)m);
    draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0);
    for (;;) {
        int dirty = 0; caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, dirty ? 0 : 50)) == 1) {
            if (e.kind == CALDERA_WINEV_MOVE) { int h = in(e.x, e.y, BX, BY, BW, BH); if (h != hover) { hover = h; dirty = 1; } }
            else if (e.kind == CALDERA_WINEV_DOWN && in(e.x, e.y, BX, BY, BW, BH)) { pressed = 1; dirty = 1; }
            else if (e.kind == CALDERA_WINEV_UP) { if (pressed && in(e.x, e.y, BX, BY, BW, BH)) { ++clicks; printf("gdemo: button clicked %d\n", clicks); } if (pressed) dirty = 1; pressed = 0; }
            else if (e.kind == CALDERA_WINEV_RESIZE) {
                int nw = e.x > MAXW ? MAXW : e.x, nh = e.y > MAXH ? MAXH : e.y;
                if (nw >= 64 && nh >= 48 && sys_window(CALDERA_WIN_RESIZE, (uint64_t)id, (uint64_t)nw, (uint64_t)nh) == 0) { pix = (uint32_t *)(uintptr_t)sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0); cw = nw; ch = nh; dirty = 1; printf("gdemo: resized %dx%d\n", cw, ch); }
            }
            else if (e.kind == CALDERA_WINEV_KEY) {
                if (e.button_or_key >= 32 && e.button_or_key < 127 && len < 36) { text[len++] = (char)e.button_or_key; text[len] = 0; dirty = 1; }
                else if (e.button_or_key == 8 && len > 0) { text[--len] = 0; dirty = 1; }
                else if (e.button_or_key == '\n') { printf("gdemo: text '%s'\n", text); len = 0; text[0] = 0; dirty = 1; }
            }
        }
        if (r < 0) { printf("gdemo: window closed, exiting\n"); return 0; }
        if (dirty) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); }
    }
}
