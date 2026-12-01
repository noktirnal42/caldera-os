#include "libc.h"
#include "gui.h"
/* gdemo: a desktop program in user space, written with the widget toolkit (user/gui.c). It opens a window through the window syscall, maps the window's picture into
 * its own address space and draws there directly, feeds the toolkit the events the compositor sends, and reports each action on the console ("gdemo: ...") so the
 * test harness can check it. Exits when its window is closed. */
#define MAXW 400
#define MAXH 300
static uint32_t *pix;                                  /* the window's picture, mapped by the kernel: drawing here shows on screen, nothing is copied */
static int cw = 320, ch = 200;
static caldera_surface s = { 0, 320, 200, 320, 0 };
static gui_t g;
static int clicks, w_clicks, w_check, w_slider, w_text;
static void num(char *out, int v) { char t[12]; int n = 0; if (v == 0) t[n++] = '0'; while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; } for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i]; out[n] = 0; }
static void draw(void) {
    s.px = pix; s.width = (uint32_t)cw; s.height = (uint32_t)ch; s.stride = (uint32_t)cw;
    caldera_gfx_fill(&s, 0, 0, cw, ch, 0x0E1012u);
    caldera_gfx_text(&s, 20, 16, "HELLO FROM A USER PROGRAM", 1, 1, CAL_FUMAROLE);
    caldera_gfx_text(&s, 20, 30, "WRITTEN WITH THE CALDERA TOOLKIT", 1, 0, CAL_ASH);
    caldera_gfx_text(&s, 20, 150, "TYPE HERE", 1, 1, CAL_ASH);
    gui_draw(&g, &s); g.dirty = 0;
}
int main(void) {
    int64_t id = sys_window(CALDERA_WIN_CREATE, 320, 200, (uint64_t)"GDEMO");
    if (id <= 0) { printf("gdemo: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t m = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0);
    if (m <= 0) { printf("gdemo: could not map the window picture (error %d)\n", (int)m); return 1; }
    pix = (uint32_t *)(uintptr_t)m;
    printf("gdemo: window %d open, picture mapped at %x\n", (int)id, (unsigned)m);
    gui_init(&g);
    int btn = gui_add(&g, GUI_BUTTON, 20, 52, 130, 32, "CLICK ME", 0); w_clicks = gui_add(&g, GUI_LABEL, 166, 64, 120, 10, "CLICKS: 0", 0);
    w_check = gui_add(&g, GUI_CHECK, 20, 94, 200, 14, "NOTIFICATIONS", 0); w_slider = gui_add(&g, GUI_SLIDER, 20, 114, 280, 20, "", 30);
    w_text = gui_add(&g, GUI_TEXT, 20, 160, 280, 26, "", 0);
    draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0);
    for (;;) {
        caldera_win_event e; int64_t r; int redraw = 0;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, g.dirty || redraw ? 0 : 50)) == 1) {
            if (e.kind == CALDERA_WINEV_RESIZE) {
                int nw = e.x > MAXW ? MAXW : e.x, nh = e.y > MAXH ? MAXH : e.y;
                if (nw >= 64 && nh >= 48 && sys_window(CALDERA_WIN_RESIZE, (uint64_t)id, (uint64_t)nw, (uint64_t)nh) == 0) { pix = (uint32_t *)(uintptr_t)sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0); cw = nw; ch = nh; redraw = 1; printf("gdemo: resized %dx%d\n", cw, ch); }
                continue;
            }
            if (e.kind == CALDERA_WINEV_CLOSE) { printf("gdemo: close requested, exiting\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0; }
            if (e.kind == CALDERA_WINEV_SCROLL || e.kind == CALDERA_WINEV_FOCUS) continue;
            gui_action a;
            if (gui_event(&g, e.kind, e.x, e.y, e.button_or_key, e.mods, &a)) {
                if (a.kind == GUI_ACT_CLICK && a.widget == btn) { ++clicks; char t[24] = "CLICKS: "; num(t + 8, clicks); gui_set_text(&g, w_clicks, t); printf("gdemo: button clicked %d\n", clicks); }
                else if (a.kind == GUI_ACT_TOGGLE && a.widget == w_check) printf("gdemo: checkbox %s\n", a.value ? "on" : "off");
                else if (a.kind == GUI_ACT_SLIDE && a.widget == w_slider) printf("gdemo: slider %d\n", a.value);
                else if (a.kind == GUI_ACT_ENTER && a.widget == w_text) { printf("gdemo: text '%s'\n", g.w[w_text].text); gui_set_text(&g, w_text, ""); }
            }
        }
        if (r < 0) { printf("gdemo: window closed, exiting\n"); return 0; }
        if (g.dirty || redraw) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); }
    }
}
