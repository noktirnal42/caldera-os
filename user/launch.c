#include "libc.h"
#include "gui.h"
#include "guilist.h"
#include "input_core.h"
/* launch: the package launcher (started by /ETC/LAUNCH.ON). It lists the installed packages (the records in /ETC/PKG) and starts the chosen one through `pkg run`, which verifies the package and starts it with
 * exactly the capabilities its signed manifest declares. Up/Down or a click choose, Enter or a double click start. It does not wait for the program (a launched program may be a window that stays open); the
 * finished `pkg` process is a zombie until the launcher exits. Logs "launch: ..." lines. */
#define PW 360
#define PH 260
#define ROWS 10
#define RY 56
#define RH 16
static uint32_t *pix; static caldera_surface s = { 0, PW, PH, PW, 0 };
static char names[32][16]; static int nn; static gl_t list; static char note[56];
static void scan(void) {
    nn = 0; int64_t fd = sys_open("/ETC/PKG", CALDERA_O_RDONLY); if (fd < 0) return; caldera_user_dirent e;
    while (nn < 32 && sys_readdir((int)fd, &e) == 1) { size_t l = strlen(e.name); if (e.is_dir || l < 5 || l - 4 > 8 || strcmp(e.name + l - 4, ".REC")) continue; memcpy(names[nn], e.name, l - 4); names[nn][l - 4] = 0; ++nn; }
    sys_close((int)fd); gl_set_count(&list, nn); if (list.sel < 0 && nn) gl_select(&list, 0);
}
static void set_note(const char *a) { int n = 0; for (; a && a[n] && n < 54; ++n) note[n] = a[n]; note[n] = 0; }
static void draw(void) {
    s.px = pix; caldera_gfx_fill(&s, 0, 0, PW, PH, 0x0E1012u);
    caldera_gfx_text(&s, 16, 14, "APPS", 2, 1, CAL_FUMAROLE); caldera_gfx_hline(&s, 12, 40, PW - 24, 0x2C2420u);
    if (!nn) { caldera_gfx_text(&s, 16, RY, "NO PACKAGES INSTALLED", 1, 1, CAL_ASH); caldera_gfx_text(&s, 16, RY + 18, "INSTALL ONE WITH: PKG INSTALL FILE.CAP", 1, 0, CAL_ASH); }
    for (int i = 0; i < ROWS; ++i) {
        int r = list.top + i; if (r >= nn) break; int y = gl_row_y(&list, r);
        if (r == list.sel) { caldera_gfx_fill(&s, 12, y, PW - 24, RH, 0x2A1C14u); caldera_gfx_fill(&s, 12, y, 2, RH, CAL_EMBER); }
        caldera_gfx_text(&s, 22, y + 5, names[r], 1, 1, r == list.sel ? CAL_FUMAROLE : CAL_ASH);
    }
    caldera_gfx_text(&s, 16, PH - 34, "UP/DOWN CHOOSE   ENTER START", 1, 0, 0x4A4E52u);
    if (note[0]) caldera_gfx_text(&s, 16, PH - 18, note, 1, 0, CAL_EMBER);
}
static void start(void) {
    if (list.sel < 0 || list.sel >= nn) return;
    char *args[] = { "pkg", "run", names[list.sel], 0 };
    int64_t pid = sys_spawn("/BIN/PKG.ELF", args, CALDERA_CAP_GUI | CALDERA_CAP_SPAWN | CALDERA_CAP_NET | CALDERA_CAP_SCREEN | CALDERA_CAP_TIME | CALDERA_CAP_DEBUG);
    printf("launch: start %s -> pid %d\n", names[list.sel], (int)pid);
    char b[56] = "STARTING "; { size_t n = strlen(b), l = strlen(names[list.sel]); memcpy(b + n, names[list.sel], l + 1); } set_note(pid > 0 ? b : "COULD NOT START");
}
int main(void) {
    int64_t id = sys_window(CALDERA_WIN_CREATE, PW, PH, (uint64_t)"APPS");
    if (id <= 0) { printf("launch: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t mp = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0); if (mp <= 0) return 1;
    pix = (uint32_t *)(uintptr_t)mp; gl_init(&list, ROWS, RH, RY); scan(); printf("launch: window %d open, %d package(s)\n", (int)id, nn);
    int dirty = 1; int64_t last_click = -10000; int last_row = -1;
    for (;;) {
        caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, dirty ? 0 : 400)) == 1) {
            if (e.kind == CALDERA_WINEV_CLOSE) { sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0; }
            if (e.kind == CALDERA_WINEV_KEY) {
                int k = e.button_or_key; dirty = 1;
                if (k == INPUT_KEY_UP) gl_move(&list, -1); else if (k == INPUT_KEY_DOWN) gl_move(&list, 1); else if (k == '\n') start(); else if (k == 'r' || k == 'R') { scan(); set_note(""); } else dirty = 0;
            } else if (e.kind == CALDERA_WINEV_DOWN && e.button_or_key == 0) {
                int row = gl_hit(&list, e.y); int64_t now = sys_time();
                if (row >= 0) { gl_select(&list, row); dirty = 1; if (row == last_row && now - last_click < 450) { start(); last_row = -1; } else { last_row = row; last_click = now; } }
            }
        }
        if (r < 0) return 0;
        if (dirty) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); dirty = 0; }
    }
}
