#include "libc.h"
#include "gui.h"
#include "termgrid.h"
/* term: the desktop terminal. A window with an 80 x 24 character grid (termgrid.c) wired to a pseudo-terminal whose far end is /BIN/SH.ELF -i. Typed keys go to the pty master (the kernel
 * line discipline does the editing and echo), what the shell writes is drawn; the mouse wheel scrolls back through 200 lines of history. Ctrl-letter sends the control character
 * (Ctrl-C interrupts the foreground program). When the grid has been quiet for a moment after a change, the non-empty rows are logged as "term: row NN: text" on the console,
 * which is how the test harness reads the screen back. Exits when the shell ends or the window is closed. */
#define PAD 6
#define CW 6
#define CH 10
#define PW (PAD * 2 + TG_COLS * CW)
#define PH (PAD * 2 + TG_ROWS * CH)
static termgrid grid;
static uint32_t *pix;
static caldera_surface s = { 0, PW, PH, PW, 0 };
static void draw(void) {
    s.px = pix;
    caldera_gfx_fill(&s, 0, 0, PW, PH, 0x0A0B0Cu);
    char line[TG_COLS + 1];
    for (int r = 0; r < TG_ROWS; ++r) { tg_row(&grid, r, line); caldera_gfx_text(&s, PAD, PAD + r * CH, line, 1, 0, CAL_FUMAROLE); }
    int cr, cc;
    if (tg_cursor_visible(&grid, &cr, &cc)) {                                       /* a block cursor with the character redrawn dark on it */
        caldera_gfx_fill(&s, PAD + cc * CW - 1, PAD + cr * CH - 1, CW, CH, CAL_EMBER);
        char ch[2] = { 0, 0 }; tg_row(&grid, cr, line); ch[0] = line[cc]; if (ch[0] != ' ') caldera_gfx_text(&s, PAD + cc * CW, PAD + cr * CH, ch, 1, 0, 0x0A0B0Cu);
    }
    if (grid.view) { char t[24]; t[0] = 0; caldera_gfx_fill(&s, PW - 70, 2, 66, 9, 0x2C2420u); caldera_gfx_text(&s, PW - 66, 3, "SCROLLBACK", 1, 0, CAL_ASH); (void)t; }
}
static void dump(void) {
    char line[TG_COLS + 1];
    for (int r = 0; r < TG_ROWS; ++r) {
        tg_row(&grid, r, line); int n = TG_COLS; while (n > 0 && line[n - 1] == ' ') --n; line[n] = 0;
        if (n) printf("term: row %d: %s\n", r, line);
    }
    printf("term: cursor %d,%d\n", grid.row, grid.col);
}
int main(void) {
    int64_t id = sys_window(CALDERA_WIN_CREATE, PW, PH, (uint64_t)"TERMINAL");
    if (id <= 0) { printf("term: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t m = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0);
    if (m <= 0) { printf("term: could not map the picture\n"); return 1; }
    pix = (uint32_t *)(uintptr_t)m;
    int pty[2];
    if (sys_openpty(pty) != 0) { printf("term: no pseudo-terminal\n"); return 1; }
    char *shargs[] = { "sh", "-i", 0 };
    sys_dup2(0, 12); sys_dup2(1, 13); sys_dup2(2, 14); sys_dup2(pty[1], 0); sys_dup2(pty[1], 1); sys_dup2(pty[1], 2);
    int64_t shpid = sys_spawn("/BIN/SH.ELF", shargs, CALDERA_CAP_SPAWN | CALDERA_CAP_NET | CALDERA_CAP_SCREEN);
    sys_dup2(12, 0); sys_dup2(13, 1); sys_dup2(14, 2); sys_close(12); sys_close(13); sys_close(14); sys_close(pty[1]);
    if (shpid <= 0) { printf("term: could not start the shell (error %d)\n", (int)shpid); return 1; }
    tg_init(&grid);
    printf("term: window %d open, shell pid %d\n", (int)id, (int)shpid);
    int dirty = 1, dumped = 1; int64_t last_change = sys_time();
    for (;;) {
        caldera_pollfd pf = { pty[0], CALDERA_POLLIN, 0 };
        while (sys_poll(&pf, 1, 0) == 1 && (pf.revents & (CALDERA_POLLIN | CALDERA_POLLHUP))) {
            char buf[256]; int64_t n = sys_read(pty[0], buf, sizeof buf);
            if (n <= 0) { printf("term: shell ended\n"); dump(); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0; }
            tg_write(&grid, buf, (unsigned)n); dirty = 1; dumped = 0; last_change = sys_time();
        }
        caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, dirty ? 0 : 15)) == 1) {
            if (e.kind == CALDERA_WINEV_CLOSE) { printf("term: close requested\n"); sys_kill((uint64_t)shpid); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0; }
            if (e.kind == CALDERA_WINEV_SCROLL) { tg_scroll_view(&grid, e.button_or_key * 3); dirty = 1; }
            else if (e.kind == CALDERA_WINEV_KEY) {
                int k = e.button_or_key; char c;
                if ((e.mods & 2) && k >= 'a' && k <= 'z') c = (char)(k - 'a' + 1);
                else if ((e.mods & 2) && k >= 'A' && k <= 'Z') c = (char)(k - 'A' + 1);
                else if (k == '\n') c = '\r';
                else if (k >= 1 && k < 128) c = (char)k;
                else continue;                                                      /* arrows and function keys: not translated yet */
                sys_write(pty[0], &c, 1);
                if (grid.view) { grid.view = 0; dirty = 1; }
            }
        }
        if (r < 0) { printf("term: window closed, exiting\n"); sys_kill((uint64_t)shpid); return 0; }
        if (dirty) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); dirty = 0; }
        if (!dumped && sys_time() - last_change > 400) { dump(); dumped = 1; }
    }
}
