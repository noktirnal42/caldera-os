#include "libc.h"
#include "gui.h"
/* gbar: a desktop top bar written as an ordinary program: it takes the BAR window role (needs CALDERA_CAP_SHELL), so the kernel's built-in bar steps aside and this one is
 * drawn instead, with a label and the uptime. Also opens a popup menu when its label is clicked. Reports "gbar: ..." lines on the console for the test harness. */
static uint32_t *pix; static int bw = 640, bh = 28;
static caldera_surface s = { 0, 0, 0, 0, 0 };
static void draw(int up) {
    s.px = pix; s.width = (uint32_t)bw; s.height = (uint32_t)bh; s.stride = (uint32_t)bw;
    caldera_gfx_fill(&s, 0, 0, bw, bh, 0x10231Cu);
    caldera_gfx_fill(&s, 0, bh - 2, bw, 2, CAL_EMBER);
    caldera_gfx_text(&s, 12, 10, "MY BAR", 1, 1, CAL_FUMAROLE);
    char t[24] = "UP "; int n = 3, v = up; char d[12]; int k = 0; if (!v) d[k++] = '0'; while (v) { d[k++] = (char)('0' + v % 10); v /= 10; } while (k) t[n++] = d[--k]; t[n++] = 'S'; t[n] = 0;
    caldera_gfx_text(&s, bw - 80, 10, t, 1, 0, CAL_ASH);
}
int main(void) {
    caldera_sysinfo si;
    if (sys_sysinfo(&si) == 0 && si.screen_w) bw = (int)si.screen_w;
    if (bw > 2048) bw = 2048;
    int64_t id = sys_window(CALDERA_WIN_CREATE, (uint64_t)bw, (uint64_t)bh, (uint64_t)"BAR");
    if (id <= 0) { printf("gbar: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t m = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0);
    if (m <= 0) { printf("gbar: could not map the picture\n"); return 1; }
    pix = (uint32_t *)(uintptr_t)m;
    int64_t r = sys_window(CALDERA_WIN_ROLE, (uint64_t)id, CALDERA_WINROLE_BAR, 0);
    printf("gbar: role bar -> %d, %d pixels wide\n", (int)r, bw);
    int64_t pop = 0, pm = 0; uint32_t *ppix = 0;
    for (;;) {
        caldera_win_event e; int64_t q;
        draw((int)(sys_time() / 1000)); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0);
        while ((q = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, 500)) == 1) {
            if (e.kind == CALDERA_WINEV_DOWN && e.x < 100 && !pop) {
                pop = sys_window(CALDERA_WIN_CREATE, 140, 60, (uint64_t)"MENU");
                if (pop > 0) { pm = sys_window(CALDERA_WIN_MAP, (uint64_t)pop, 0, 0); ppix = (uint32_t *)(uintptr_t)pm;
                    for (int i = 0; i < 140 * 60; ++i) ppix[i] = 0x2B2118u;
                    printf("gbar: popup -> %d\n", (int)sys_window(CALDERA_WIN_ROLE, (uint64_t)pop, CALDERA_WINROLE_POPUP, (uint64_t)(8 | (30 << 16)))); }
            }
            if (e.kind == CALDERA_WINEV_CLOSE) { printf("gbar: close request\n"); return 0; }
        }
        if (q < 0) return 0;
        if (pop > 0) { caldera_win_event pe; int64_t pq; while ((pq = sys_window(CALDERA_WIN_EVENT, (uint64_t)pop, (uint64_t)&pe, 0)) == 1) if (pe.kind == CALDERA_WINEV_CLOSE) { sys_window(CALDERA_WIN_CLOSE, (uint64_t)pop, 0, 0); pop = 0; printf("gbar: popup dismissed\n"); } if (pq < 0) pop = 0; }
    }
}
