#include "libc.h"
#include "gui.h"
#include "fmodel.h"
#include "timeutil.h"
#include "input_core.h"
/* files: the desktop file manager. A window with the current folder's path, a sortable-by-default list (folders first) with size and modification time, a scrollbar, and a status line.
 * Mouse: click selects, double-click opens a folder, the wheel scrolls, clicking the scrollbar track pages. Keyboard: Up/Down/PgUp/PgDn/Home/End move, Enter opens, Backspace goes up,
 * F2 renames, Ctrl-N makes a folder (type the name, Enter), Delete deletes (press twice to confirm; folders must be empty), Esc cancels. Everything it does is logged on the console as
 * "files: ..." lines so the test harness can follow it; the model (what is shown, sorting, name checking) is user/fmodel.c. */
#define PW 520
#define PH 300
#define LIST_Y 38
#define ROW_H 14
#define ROWS 17
static fm_t fm;
static uint32_t *pix;
static caldera_surface s = { 0, PW, PH, PW, 0 };
static char status[64];
static void set_status(const char *a, const char *b) { int n = 0; for (; a && a[n] && n < 60; ++n) status[n] = a[n]; for (int i = 0; b && b[i] && n < 63; ++i) status[n++] = b[i]; status[n] = 0; }
static void relist(const char *keep) {
    int64_t fd = sys_open(fm.path, CALDERA_O_RDONLY | CALDERA_O_DIRECTORY);
    int path_len = (int)strlen(fm.path); (void)path_len;
    char path[FM_PATH]; memcpy(path, fm.path, strlen(fm.path) + 1);
    fm_set_path(&fm, path);
    if (fd < 0) { printf("files: cannot open %s (error %d)\n", path, (int)fd); set_status("CANNOT OPEN FOLDER", 0); fm_sort(&fm, 0); return; }
    caldera_user_dirent e; int64_t r;
    while ((r = sys_readdir(fd, &e)) == 1) fm_add(&fm, e.name, e.is_dir, e.size, e.mtime);
    sys_close(fd);
    fm_sort(&fm, keep);
    printf("files: dir %s: %d entries%s\n", fm.path, fm.n, fm.truncated ? " (more than shown)" : "");
    for (int i = 0; i < fm.n && i < 60; ++i) printf("files: row %d: %c %s\n", i, fm.e[i].is_dir ? 'D' : 'F', fm.e[i].name);
}
static void open_dir(const char *path, const char *keep) { fm_set_path(&fm, path); relist(keep); set_status(0, 0); }
static void draw(void) {
    s.px = pix;
    caldera_gfx_fill(&s, 0, 0, PW, PH, 0x0E1012u);
    caldera_gfx_fill(&s, 0, 0, PW, 22, 0x15181Bu); caldera_gfx_hline(&s, 0, 22, PW, 0x2C2420u);
    caldera_gfx_text(&s, 8, 7, "PATH", 1, 1, CAL_ASH); caldera_gfx_text(&s, 44, 7, fm.path, 1, 0, CAL_FUMAROLE);
    caldera_gfx_text(&s, 26, 27, "NAME", 1, 1, CAL_ASH); caldera_gfx_text(&s, 340, 27, "SIZE", 1, 1, CAL_ASH); caldera_gfx_text(&s, 392, 27, "MODIFIED", 1, 1, CAL_ASH);
    caldera_gfx_hline(&s, 0, LIST_Y - 2, PW, 0x2C2420u);
    gl_t *l = &fm.list;
    for (int i = 0; i < ROWS; ++i) {
        int r = l->top + i; if (r >= fm.n) break;
        const fm_entry *e = &fm.e[r]; int y = gl_row_y(l, r);
        if (r == l->sel) { caldera_gfx_fill(&s, 0, y, PW - 12, ROW_H, 0x2A1C14u); caldera_gfx_fill(&s, 0, y, 2, ROW_H, CAL_EMBER); }
        if (e->is_dir) caldera_gfx_fill(&s, 8, y + 3, 11, 8, CAL_EMBER); else { caldera_gfx_rect(&s, 9, y + 2, 8, 10, 1, CAL_ASH); }
        char nm[40]; int n = 0; for (; e->name[n] && n < 36; ++n) nm[n] = e->name[n]; nm[n] = 0;
        caldera_gfx_text(&s, 26, y + 3, nm, 1, 0, e->is_dir ? CAL_FUMAROLE : 0xC8CCC8u);
        if (!e->is_dir) { char sz[12]; fm_format_size(e->size, sz); caldera_gfx_text(&s, 340, y + 3, sz, 1, 0, CAL_ASH); }
        if (e->mtime) { char when[20]; caldera_format_iso(e->mtime, when); when[16] = 0; caldera_gfx_text(&s, 392, y + 3, when, 1, 0, CAL_ASH); }
    }
    { int off, len, track = ROWS * ROW_H; gl_thumb(l, track, &off, &len);                                 /* the scrollbar */
      caldera_gfx_fill(&s, PW - 10, LIST_Y, 8, track, 0x15181Bu); if (l->n > l->rows) caldera_gfx_fill(&s, PW - 10, LIST_Y + off, 8, len, 0x4A4E52u); }
    caldera_gfx_hline(&s, 0, PH - 22, PW, 0x2C2420u);
    if (fm.edit_mode) {
        char t[80]; int n = 0; const char *lead = fm.edit_mode == FM_EDIT_RENAME ? "RENAME TO: " : "NEW FOLDER: ";
        for (int i = 0; lead[i]; ++i) t[n++] = lead[i]; for (int i = 0; i < fm.edit_len; ++i) t[n++] = fm.edit[i]; t[n++] = '_'; t[n] = 0;
        caldera_gfx_text(&s, 8, PH - 15, t, 1, 0, fm_edit_valid(&fm) ? CAL_FUMAROLE : CAL_EMBER);
    } else if (status[0]) caldera_gfx_text(&s, 8, PH - 15, status, 1, 0, CAL_EMBER);
    else { char t[40] = ""; int n = 0; int c = fm.n; char d[12]; int k = 0; if (!c) d[k++] = '0'; while (c) { d[k++] = (char)('0' + c % 10); c /= 10; } while (k) t[n++] = d[--k]; const char *w = fm.n == 1 ? " ITEM" : " ITEMS"; for (int i = 0; w[i]; ++i) t[n++] = w[i]; t[n] = 0; caldera_gfx_text(&s, 8, PH - 15, t, 1, 0, CAL_ASH); }
}
static void do_commit(void) {
    char from[FM_PATH], to[FM_PATH];
    if (fm.edit_mode == FM_EDIT_RENAME) {
        const fm_entry *sel = fm_selected(&fm);
        if (!sel || !fm_child_path(&fm, sel->name, from, sizeof from) || !fm_child_path(&fm, fm.edit, to, sizeof to)) { fm_edit_cancel(&fm); return; }
        char keep[FM_NAME]; memcpy(keep, fm.edit, (size_t)fm.edit_len + 1); char old[FM_NAME]; memcpy(old, sel->name, strlen(sel->name) + 1);
        int64_t r = sys_rename(from, to, 0);
        fm_edit_cancel(&fm);
        if (r < 0) { printf("files: rename failed (error %d)\n", (int)r); set_status("RENAME FAILED", 0); return; }
        printf("files: renamed %s -> %s\n", old, keep); relist(keep); set_status(0, 0);
    } else if (fm.edit_mode == FM_EDIT_NEWDIR) {
        if (!fm_child_path(&fm, fm.edit, to, sizeof to)) { fm_edit_cancel(&fm); return; }
        char keep[FM_NAME]; memcpy(keep, fm.edit, (size_t)fm.edit_len + 1);
        int64_t r = sys_mkdir(to);
        fm_edit_cancel(&fm);
        if (r < 0) { printf("files: new folder failed (error %d)\n", (int)r); set_status("NEW FOLDER FAILED", 0); return; }
        printf("files: created %s\n", keep); relist(keep); set_status(0, 0);
    }
}
static void open_selected(void) {
    const fm_entry *e = fm_selected(&fm); char p[FM_PATH]; if (!e) return;
    if (!fm_child_path(&fm, e->name, p, sizeof p)) { set_status("PATH TOO LONG", 0); return; }
    if (e->is_dir) open_dir(p, 0);
    else { char sz[12]; fm_format_size(e->size, sz); printf("files: file %s, %s\n", e->name, sz); set_status(e->name, " - NO VIEWER YET"); }
}
static void go_up(void) { char up[FM_PATH], from[FM_NAME]; int i = (int)strlen(fm.path); while (i > 0 && fm.path[i - 1] != '/') --i; int n = 0; for (; fm.path[i + n] && n < FM_NAME - 1; ++n) from[n] = fm.path[i + n]; from[n] = 0;
    if (!strcmp(fm.path, "/")) return; fm_parent_path(&fm, up, sizeof up); open_dir(up, from); }
static void do_delete(void) {
    const fm_entry *e = fm_selected(&fm); char p[FM_PATH]; if (!e || !fm_child_path(&fm, e->name, p, sizeof p)) return;
    char name[FM_NAME]; memcpy(name, e->name, strlen(e->name) + 1); int sel = fm.list.sel;
    int64_t r = sys_unlink(p);
    if (r < 0) { printf("files: delete failed (error %d)\n", (int)r); set_status(e->is_dir ? "FOLDER IS NOT EMPTY" : "DELETE FAILED", 0); return; }
    printf("files: deleted %s\n", name); relist(0); fm.list.sel = -1; gl_select(&fm.list, sel); set_status(0, 0);
}
int main(void) {
    int64_t id = sys_window(CALDERA_WIN_CREATE, PW, PH, (uint64_t)"FILES");
    if (id <= 0) { printf("files: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t m = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0);
    if (m <= 0) { printf("files: could not map the picture\n"); return 1; }
    pix = (uint32_t *)(uintptr_t)m;
    fm_init(&fm, ROWS, ROW_H, LIST_Y);
    open_dir("/", 0);
    printf("files: window %d open\n", (int)id);
    int dirty = 1, last_row = -1; int64_t last_click = -10000;
    for (;;) {
        caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, dirty ? 0 : 200)) == 1) {
            if (e.kind == CALDERA_WINEV_CLOSE) { printf("files: close requested\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0; }
            if (e.kind == CALDERA_WINEV_SCROLL) { int t0 = fm.list.top; gl_scroll(&fm.list, -e.button_or_key * 3); if (fm.list.top != t0) { printf("files: top %d\n", fm.list.top); dirty = 1; } }
            else if (e.kind == CALDERA_WINEV_DOWN && e.button_or_key == 0) {
                if (e.x >= PW - 10 && e.y >= LIST_Y && e.y < LIST_Y + ROWS * ROW_H) {                         /* the scrollbar track pages */
                    int off, len; gl_thumb(&fm.list, ROWS * ROW_H, &off, &len); int ry = e.y - LIST_Y;
                    gl_scroll(&fm.list, ry < off ? -ROWS : ry >= off + len ? ROWS : 0); printf("files: top %d\n", fm.list.top); dirty = 1;
                } else {
                    int row = gl_hit(&fm.list, e.y); int64_t now = sys_time();
                    if (row >= 0 && !fm.edit_mode) {
                        int again = row == last_row && now - last_click < 450; fm.confirm_delete = 0; set_status(0, 0);
                        gl_select(&fm.list, row); printf("files: selected %s\n", fm.e[row].name);
                        last_row = row; last_click = now; dirty = 1;
                        if (again && fm.e[row].is_dir) { open_selected(); last_row = -1; }
                    }
                }
            } else if (e.kind == CALDERA_WINEV_KEY) {
                int k = e.button_or_key; dirty = 1;
                if (fm.edit_mode) {
                    if (k == '\n') { if (fm_edit_valid(&fm)) do_commit(); else set_status(0, 0); }
                    else if (k == 27) { fm_edit_cancel(&fm); }
                    else fm_edit_key(&fm, k);
                } else if (k == INPUT_KEY_UP) { gl_move(&fm.list, -1); fm.confirm_delete = 0; set_status(0, 0); }
                else if (k == INPUT_KEY_DOWN) { gl_move(&fm.list, 1); fm.confirm_delete = 0; set_status(0, 0); }
                else if (k == INPUT_KEY_PGUP) gl_move(&fm.list, -ROWS);
                else if (k == INPUT_KEY_PGDN) gl_move(&fm.list, ROWS);
                else if (k == INPUT_KEY_HOME) gl_select(&fm.list, 0);
                else if (k == INPUT_KEY_END) gl_select(&fm.list, fm.n - 1);
                else if (k == '\n') open_selected();
                else if (k == 8) go_up();
                else if (k == INPUT_KEY_F1 + 1) { if (fm_edit_begin(&fm, FM_EDIT_RENAME)) set_status(0, 0); }
                else if ((e.mods & INPUT_MOD_CTRL) && (k == 'n' || k == 'N')) { fm_edit_begin(&fm, FM_EDIT_NEWDIR); set_status(0, 0); }
                else if (k == 127) { int a = fm_ask_delete(&fm); if (a == 1) { const fm_entry *se = fm_selected(&fm); set_status("DELETE? PRESS DELETE AGAIN: ", se ? se->name : 0); printf("files: delete requested\n"); } else if (a == 2) do_delete(); }
                else dirty = 0;
                if (fm.list.sel >= 0 && (k == INPUT_KEY_UP || k == INPUT_KEY_DOWN || k == INPUT_KEY_PGUP || k == INPUT_KEY_PGDN || k == INPUT_KEY_HOME || k == INPUT_KEY_END)) printf("files: selected %s\n", fm.e[fm.list.sel].name);
            }
        }
        if (r < 0) { printf("files: window closed, exiting\n"); return 0; }
        if (dirty) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); dirty = 0; }
    }
}
