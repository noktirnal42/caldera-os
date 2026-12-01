#include "libc.h"
#include "gui.h"
#include "mmodel.h"
#include "fmodel.h"
#include "smodel.h"
#include "input_core.h"
/* mon: the activity monitor. The header shows uptime, memory used and free (with a bar) and the process count; the table lists every process the kernel knows (including finished ones nobody has
 * waited for): pid, parent, state, memory, capability letters (D debug, S spawn, N net, B boot, T time, G gui, H shell) and program name. Click a column heading or press 1-4 to sort (pid,
 * memory, name, state); Up/Down/PgUp/PgDn/wheel move the selection. Refreshes once a second, keeping the selection on the same process. Logs "mon: ..." lines for the test harness. */
#define PW 500
#define PH 330
#define LIST_Y 92
#define ROW_H 14
#define ROWS 16
static mm_t mm;
static uint32_t *pix;
static caldera_surface s = { 0, PW, PH, PW, 0 };
static caldera_sysinfo si;
static void refresh(void) {
    mm_begin(&mm);
    caldera_procinfo pi;
    for (uint64_t i = 0; i < 64 && sys_procinfo(i, &pi) == 1; ++i) mm_add(&mm, pi.pid, pi.ppid, pi.state, pi.caps, pi.mem_bytes, pi.name);
    mm_end(&mm);
    sys_sysinfo(&si);
}
static void dump(void) {
    printf("mon: %d processes, sorted by %d\n", mm.n, mm.sort);
    for (int i = 0; i < mm.n && i < 20; ++i) printf("mon: row %d: %u %s %s\n", i, mm.p[i].pid, mm_state_text(mm.p[i].state), mm.p[i].name);
}
static void udec(char *o, uint64_t v) { char t[24]; int n = 0, k = 0; do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k) o[n++] = t[--k]; o[n] = 0; }
static const int colx[] = { 8, 56, 104, 160, 240, 310 };
static void draw(void) {
    s.px = pix; char b[64], t[24];
    caldera_gfx_fill(&s, 0, 0, PW, PH, 0x0E1012u);
    caldera_gfx_fill(&s, 0, 0, PW, 60, 0x15181Bu); caldera_gfx_hline(&s, 0, 60, PW, 0x2C2420u);
    sm_fmt_uptime(si.uptime_ms, t); caldera_gfx_text(&s, 8, 8, "UPTIME", 1, 1, CAL_ASH); caldera_gfx_text(&s, 60, 8, t, 1, 0, CAL_FUMAROLE);
    caldera_gfx_text(&s, 200, 8, "PROCESSES", 1, 1, CAL_ASH); udec(b, mm.n); caldera_gfx_text(&s, 280, 8, b, 1, 0, CAL_FUMAROLE);
    uint64_t used = si.mem_total > si.mem_free ? si.mem_total - si.mem_free : 0; int pct = mm_percent(used, si.mem_total);
    caldera_gfx_text(&s, 8, 26, "MEMORY", 1, 1, CAL_ASH);
    char u[12], tt[12]; fm_format_size((uint32_t)(used > 0xFFFFFFFFull ? 0xFFFFFFFFu : used), u); fm_format_size((uint32_t)(si.mem_total > 0xFFFFFFFFull ? 0xFFFFFFFFu : si.mem_total), tt);
    int n = 0; for (int i = 0; u[i]; ++i) b[n++] = u[i]; const char *of = " OF "; for (int i = 0; of[i]; ++i) b[n++] = of[i]; for (int i = 0; tt[i]; ++i) b[n++] = tt[i]; b[n] = 0;
    caldera_gfx_text(&s, 60, 26, b, 1, 0, CAL_FUMAROLE);
    caldera_gfx_fill(&s, 8, 42, 300, 8, 0x242628u); caldera_gfx_fill(&s, 8, 42, 300 * pct / 100 + (pct > 0 ? 1 : 0), 8, CAL_EMBER);
    udec(b, (uint64_t)pct); n = (int)strlen(b); b[n++] = '%'; b[n] = 0; caldera_gfx_text(&s, 318, 42, b, 1, 0, CAL_ASH);
    static const char *heads[] = { "PID", "PPID", "STATE", "MEMORY", "RIGHTS", "NAME" }; static const int sort_of[] = { MM_SORT_PID, -1, MM_SORT_STATE, MM_SORT_MEM, -1, MM_SORT_NAME };
    for (int i = 0; i < 6; ++i) caldera_gfx_text(&s, colx[i], LIST_Y - 20, heads[i], 1, 1, sort_of[i] == mm.sort ? CAL_EMBER : CAL_ASH);
    caldera_gfx_hline(&s, 0, LIST_Y - 6, PW, 0x2C2420u);
    gl_t *l = &mm.list;
    for (int i = 0; i < ROWS; ++i) {
        int r = l->top + i; if (r >= mm.n) break; const mm_proc *p = &mm.p[r]; int y = gl_row_y(l, r);
        if (r == l->sel) { caldera_gfx_fill(&s, 0, y, PW - 12, ROW_H, 0x2A1C14u); caldera_gfx_fill(&s, 0, y, 2, ROW_H, CAL_EMBER); }
        uint32_t col = p->state == 1 ? CAL_FUMAROLE : p->state == 3 ? CAL_EMBER : CAL_ASH;
        udec(b, p->pid); caldera_gfx_text(&s, colx[0], y + 3, b, 1, 0, col); udec(b, p->ppid); caldera_gfx_text(&s, colx[1], y + 3, b, 1, 0, col);
        caldera_gfx_text(&s, colx[2], y + 3, mm_state_text(p->state), 1, 0, col);
        fm_format_size((uint32_t)(p->mem > 0xFFFFFFFFull ? 0xFFFFFFFFu : p->mem), t); caldera_gfx_text(&s, colx[3], y + 3, t, 1, 0, col);
        mm_caps_text(p->caps, t); caldera_gfx_text(&s, colx[4], y + 3, t, 1, 0, CAL_ASH); caldera_gfx_text(&s, colx[5], y + 3, p->name, 1, 0, col);
    }
    { int off, len, track = ROWS * ROW_H; gl_thumb(l, track, &off, &len); caldera_gfx_fill(&s, PW - 10, LIST_Y, 8, track, 0x15181Bu); if (l->n > l->rows) caldera_gfx_fill(&s, PW - 10, LIST_Y + off, 8, len, 0x4A4E52u); }
}
int main(void) {
    int64_t id = sys_window(CALDERA_WIN_CREATE, PW, PH, (uint64_t)"MONITOR");
    if (id <= 0) { printf("mon: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t m = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0);
    if (m <= 0) { printf("mon: could not map the picture\n"); return 1; }
    pix = (uint32_t *)(uintptr_t)m;
    mm_init(&mm, ROWS, ROW_H, LIST_Y); refresh(); printf("mon: window %d open\n", (int)id); dump();
    int dirty = 1; int64_t last = sys_time();
    for (;;) {
        caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, dirty ? 0 : 200)) == 1) {
            if (e.kind == CALDERA_WINEV_CLOSE) { printf("mon: close requested\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0; }
            if (e.kind == CALDERA_WINEV_SCROLL) { gl_scroll(&mm.list, -e.button_or_key * 3); dirty = 1; }
            else if (e.kind == CALDERA_WINEV_DOWN && e.button_or_key == 0) {
                if (e.y >= LIST_Y - 22 && e.y < LIST_Y - 8) { int c = 5; while (c > 0 && e.x < colx[c] - 4) --c; static const int so[] = { MM_SORT_PID, -1, MM_SORT_STATE, MM_SORT_MEM, -1, MM_SORT_NAME }; if (so[c] >= 0) { mm_set_sort(&mm, so[c]); dump(); dirty = 1; } }
                else { int row = gl_hit(&mm.list, e.y); if (row >= 0) { gl_select(&mm.list, row); mm.sel_pid = mm.p[row].pid; printf("mon: selected %u %s\n", mm.p[row].pid, mm.p[row].name); dirty = 1; } }
            } else if (e.kind == CALDERA_WINEV_KEY) {
                int k = e.button_or_key; dirty = 1;
                if (k >= '1' && k <= '4') { mm_set_sort(&mm, k == '1' ? MM_SORT_PID : k == '2' ? MM_SORT_MEM : k == '3' ? MM_SORT_NAME : MM_SORT_STATE); dump(); }
                else if (k == INPUT_KEY_UP) gl_move(&mm.list, -1); else if (k == INPUT_KEY_DOWN) gl_move(&mm.list, 1);
                else if (k == INPUT_KEY_PGUP) gl_move(&mm.list, -ROWS); else if (k == INPUT_KEY_PGDN) gl_move(&mm.list, ROWS);
                else dirty = 0;
                if (dirty && mm_selected(&mm)) mm.sel_pid = mm_selected(&mm)->pid;
            }
        }
        if (r < 0) { printf("mon: window closed, exiting\n"); return 0; }
        int64_t now = sys_time();
        if (now - last >= 1000) { refresh(); last = now; dirty = 1; }
        if (dirty) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); dirty = 0; }
    }
}
