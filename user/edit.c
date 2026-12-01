#include "libc.h"
#include "gui.h"
#include "emodel.h"
#include "input_core.h"
/* edit: the desktop text editor. Opens the file named on the command line (default /NOTES.TXT; a missing file starts empty and is created on the first save), shows it with line numbers,
 * and lets you type, move (arrows, Home/End, PgUp/PgDn, Ctrl-Home/End, mouse click, wheel), delete, and save with Ctrl-S. Ctrl-Q or the close box quits; with unsaved changes the first
 * request only warns, the second discards. Tabs are expanded to spaces on load. ASCII text only; no selection, clipboard, search or undo yet. The model is user/emodel.c; the program logs
 * "edit: ..." lines (what it did, and the cursor after a pause) for the test harness. */
#define CW 6
#define CH 10
#define COLS 72
#define ROWS 24
#define GUTTER 34
#define TX (GUTTER + 6)
#define TY 24
#define PW (TX + COLS * CW + 6)
#define PH (TY + ROWS * CH + 20)
static em_t ed;
static char path[128] = "/NOTES.TXT";
static uint32_t *pix;
static caldera_surface s = { 0, PW, PH, PW, 0 };
static char status[72];
static int warned;
static void set_status(const char *a) { int n = 0; for (; a && a[n] && n < 70; ++n) status[n] = a[n]; status[n] = 0; }
static void num(char *out, int v) { char t[12]; int n = 0; if (v <= 0) t[n++] = '0'; while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; } for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i]; out[n] = 0; }
static void load_file(void) {
    static char data[EM_MAX + 1];
    int64_t fd = sys_open(path, CALDERA_O_RDONLY); int n = 0;
    if (fd >= 0) { int64_t r; while (n < EM_MAX && (r = sys_read((int)fd, data + n, (size_t)(EM_MAX - n))) > 0) n += (int)r; sys_close((int)fd); }
    em_init(&ed); em_load(&ed, data, fd >= 0 ? n : 0);
    printf("edit: opened %s (%s, %d bytes, %d lines)\n", path, fd >= 0 ? "existing" : "new file", fd >= 0 ? n : 0, em_lines(&ed));
    if (ed.tabs_converted) set_status("TABS WERE CONVERTED TO SPACES"); else if (ed.replaced) set_status("NON-ASCII BYTES SHOWN AS ?");
}
static int save_file(void) {
    int64_t fd = sys_open(path, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC);
    if (fd < 0) { printf("edit: save failed (error %d)\n", (int)fd); set_status("SAVE FAILED"); return 0; }
    int bad = ed.len && write_all((int)fd, ed.buf, (size_t)ed.len); sys_close((int)fd);
    if (bad) { printf("edit: save failed (write)\n"); set_status("SAVE FAILED"); return 0; }
    ed.dirty = 0; warned = 0; printf("edit: saved %s, %d bytes\n", path, ed.len); set_status("SAVED"); return 1;
}
static void draw(void) {
    s.px = pix;
    caldera_gfx_fill(&s, 0, 0, PW, PH, 0x0E1012u);
    caldera_gfx_fill(&s, 0, 0, PW, 20, 0x15181Bu); caldera_gfx_hline(&s, 0, 20, PW, 0x2C2420u);
    caldera_gfx_text(&s, 8, 6, path, 1, 0, CAL_FUMAROLE); if (ed.dirty) caldera_gfx_text(&s, PW - 70, 6, "MODIFIED", 1, 0, CAL_EMBER);
    caldera_gfx_fill(&s, 0, TY, GUTTER, ROWS * CH + 2, 0x121416u);
    int cl, cc; em_cursor_pos(&ed, &cl, &cc);
    int nl = em_lines(&ed);
    for (int r = 0; r < ROWS; ++r) {
        int line = ed.top + r; if (line >= nl) break;
        int y = TY + 1 + r * CH;
        char ln[12]; num(ln, line + 1); int w = (int)strlen(ln); caldera_gfx_text(&s, GUTTER - 4 - w * CW, y, ln, 1, 0, line == cl ? CAL_EMBER : 0x4A4E52u);
        int st = em_line_start(&ed, line), len = em_line_len(&ed, line); char row[COLS + 1]; int k = 0;
        for (int c = ed.left; c < len && k < COLS; ++c) row[k++] = ed.buf[st + c]; row[k] = 0;
        if (k) caldera_gfx_text(&s, TX, y, row, 1, 0, CAL_FUMAROLE);
    }
    if (cl >= ed.top && cl < ed.top + ROWS && cc >= ed.left && cc < ed.left + COLS) {          /* block cursor with the character redrawn dark on it */
        int x = TX + (cc - ed.left) * CW, y = TY + 1 + (cl - ed.top) * CH;
        caldera_gfx_fill(&s, x - 1, y - 1, CW, CH, CAL_EMBER);
        if (cc < em_line_len(&ed, cl)) { char ch[2] = { ed.buf[em_line_start(&ed, cl) + cc], 0 }; caldera_gfx_text(&s, x, y, ch, 1, 0, 0x0A0B0Cu); }
    }
    caldera_gfx_hline(&s, 0, PH - 16, PW, 0x2C2420u);
    char pos[40] = "LINE "; num(pos + 5, cl + 1); int n = (int)strlen(pos); pos[n++] = ' '; pos[n++] = 'C'; pos[n++] = 'O'; pos[n++] = 'L'; pos[n++] = ' '; num(pos + n, cc + 1);
    caldera_gfx_text(&s, 8, PH - 12, status[0] ? status : pos, 1, 0, status[0] ? CAL_EMBER : CAL_ASH);
    if (status[0]) caldera_gfx_text(&s, PW - 100, PH - 12, pos, 1, 0, CAL_ASH);
}
int main(int argc, char **argv) {
    if (argc > 1 && strlen(argv[1]) < sizeof path) memcpy(path, argv[1], strlen(argv[1]) + 1);
    int64_t id = sys_window(CALDERA_WIN_CREATE, PW, PH, (uint64_t)"EDIT");
    if (id <= 0) { printf("edit: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t m = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0);
    if (m <= 0) { printf("edit: could not map the picture\n"); return 1; }
    pix = (uint32_t *)(uintptr_t)m;
    load_file();
    printf("edit: window %d open\n", (int)id);
    int dirty_view = 1, logged = 0; int64_t last_change = sys_time();
    for (;;) {
        caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, dirty_view ? 0 : 50)) == 1) {
            if (e.kind == CALDERA_WINEV_CLOSE) {
                if (ed.dirty && !warned) { warned = 1; set_status("UNSAVED CHANGES - CLOSE AGAIN TO DISCARD"); printf("edit: close requested with unsaved changes\n"); dirty_view = 1; continue; }
                printf("edit: close requested\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0;
            }
            if (e.kind == CALDERA_WINEV_SCROLL) { em_scroll(&ed, -e.button_or_key * 3, ROWS); dirty_view = 1; logged = 0; last_change = sys_time(); }
            else if (e.kind == CALDERA_WINEV_DOWN && e.button_or_key == 0) {
                if (e.x >= TX - 3 && e.y >= TY) { em_set_cursor(&ed, ed.top + (e.y - TY) / CH, ed.left + (e.x - TX + CW / 2) / CW); set_status(0); warned = 0; dirty_view = 1; logged = 0; last_change = sys_time(); }
            } else if (e.kind == CALDERA_WINEV_KEY) {
                int k = e.button_or_key, ctrl = (e.mods & INPUT_MOD_CTRL) != 0; int touched = 1;
                if (!(ctrl && (k == 'q' || k == 'Q'))) warned = 0;                                          /* any other key withdraws the discard warning */
                set_status(0);
                if (ctrl && (k == 's' || k == 'S')) save_file();
                else if (ctrl && (k == 'q' || k == 'Q')) {
                    if (ed.dirty && !warned) { warned = 1; set_status("UNSAVED CHANGES - CTRL-Q AGAIN TO DISCARD"); printf("edit: quit requested with unsaved changes\n"); }
                    else { printf("edit: quit\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0; }
                }
                else if (k == INPUT_KEY_LEFT) em_left(&ed); else if (k == INPUT_KEY_RIGHT) em_right(&ed);
                else if (k == INPUT_KEY_UP) em_up(&ed); else if (k == INPUT_KEY_DOWN) em_down(&ed);
                else if (k == INPUT_KEY_HOME) { if (ctrl) em_text_start(&ed); else em_home(&ed); }
                else if (k == INPUT_KEY_END) { if (ctrl) em_text_end(&ed); else em_end(&ed); }
                else if (k == INPUT_KEY_PGUP) em_page(&ed, -ROWS); else if (k == INPUT_KEY_PGDN) em_page(&ed, ROWS);
                else if (k == 8) { if (!em_backspace(&ed)) touched = 0; } else if (k == 127) { if (!em_delete(&ed)) touched = 0; }
                else if (k == '\t') { int l, c; em_cursor_pos(&ed, &l, &c); int sp = 4 - c % 4; for (int i = 0; i < sp; ++i) em_insert(&ed, ' '); }
                else if (!ctrl && (k == '\n' || (k >= 32 && k < 127))) { if (!em_insert(&ed, k)) { set_status("FILE IS FULL"); } }
                else touched = 0;
                if (touched) { dirty_view = 1; logged = 0; last_change = sys_time(); }
            }
            em_scroll_to_cursor(&ed, ROWS, COLS);
        }
        if (r < 0) { printf("edit: window closed, exiting\n"); return 0; }
        if (dirty_view) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); dirty_view = 0; }
        if (!logged && sys_time() - last_change > 300) { int l, c; em_cursor_pos(&ed, &l, &c); printf("edit: cursor %d,%d top %d left %d len %d dirty %d\n", l, c, ed.top, ed.left, ed.len, ed.dirty); logged = 1; }
    }
}
