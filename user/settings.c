#include "libc.h"
#include "gui.h"
#include "smodel.h"
#include "fmodel.h"
#include "timeutil.h"
#include "input_core.h"
#include "ipv6addr.h"
/* settings: the desktop settings app. Three pages: Date & Time (the local time, and the time zone: type to filter the installed zones, Enter or double-click applies it through /BIN/TZ.ELF,
 * which also remembers it in /ETC/TZ for the next boot), Network (the IPv6 addresses the kernel learned), About (interface version, memory, processes, uptime, screen). Keys: F1 F2 F3 or a click
 * on the sidebar change page; on the zone page type to filter, Up/Down/PgUp/PgDn/wheel move, Enter applies, Esc clears the filter. Logs "settings: ..." lines for the test harness. */
#define PW 500
#define PH 320
#define SIDE 112
#define ZROWS 10
#define ZY 150
#define ZROW_H 14
static sm_t sm;
static uint32_t *pix;
static caldera_surface s = { 0, PW, PH, PW, 0 };
static char current_zone[SM_ZONE_NAME] = "UTC", note[64];
static void set_note(const char *a) { int n = 0; for (; a && a[n] && n < 62; ++n) note[n] = a[n]; note[n] = 0; }
static void read_current_zone(void) {
    int64_t fd = sys_open("/ETC/TZ", CALDERA_O_RDONLY); if (fd < 0) return;
    char b[SM_ZONE_NAME]; int64_t n = sys_read((int)fd, b, sizeof b - 1); sys_close((int)fd); if (n <= 0) return;
    while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == '\r' || b[n - 1] == ' ')) --n; b[n] = 0; memcpy(current_zone, b, (size_t)n + 1);
}
static void walk(const char *dir, const char *prefix, int depth) {
    int64_t fd = sys_open(dir, CALDERA_O_RDONLY); if (fd < 0) return;
    caldera_user_dirent e;
    while (sys_readdir((int)fd, &e) == 1) {
        if (e.name[0] == '.' || strlen(e.name) > 30) continue;
        char sub[128], shown[SM_ZONE_NAME]; size_t a = strlen(dir), b = strlen(prefix);
        if (a + strlen(e.name) + 2 > sizeof sub || b + strlen(e.name) + 2 > sizeof shown) continue;
        memcpy(sub, dir, a); sub[a] = '/'; memcpy(sub + a + 1, e.name, strlen(e.name) + 1);
        memcpy(shown, prefix, b); memcpy(shown + b, e.name, strlen(e.name) + 1);
        if (e.is_dir) { if (depth < 3) { size_t l = strlen(shown); shown[l] = '/'; shown[l + 1] = 0; walk(sub, shown, depth + 1); } } else sm_add_zone(&sm, shown);
    }
    sys_close((int)fd);
}
static void time_info(char *when, char *zone_line) {
    caldera_clock_info ci; caldera_time_info ti; char off[12];
    if (sys_clock_get(&ci) < 0 || sys_clock_info(&ti) < 0) { memcpy(when, "NO CLOCK", 9); zone_line[0] = 0; return; }
    char iso[20]; caldera_format_iso((int64_t)ci.seconds + ti.utoff, iso); memcpy(when, iso, 20);
    sm_fmt_offset(ti.utoff, off); int n = 0; for (const char *p = ti.abbr; *p && n < 10; ++p) zone_line[n++] = *p; zone_line[n++] = ' '; for (const char *p = off; *p; ++p) zone_line[n++] = *p;
    if (ti.isdst) { const char *d = " DST"; for (; *d; ++d) zone_line[n++] = *d; }
    zone_line[n] = 0;
}
static void apply_zone(void) {
    const char *z = sm_selected_zone(&sm); if (!z) return;
    char name[SM_ZONE_NAME]; memcpy(name, z, strlen(z) + 1);
    char *args[] = { "tz", name, 0 };
    int64_t pid = sys_spawn("/BIN/TZ.ELF", args, CALDERA_CAP_TIME), status = -1;
    if (pid > 0) sys_wait((uint64_t)pid, &status);
    char when[20], zl[40]; time_info(when, zl);
    if (pid <= 0 || status != 0) { printf("settings: zone %s refused (tz exit %d)\n", name, (int)status); set_note("COULD NOT CHANGE THE TIME ZONE"); return; }
    memcpy(current_zone, name, strlen(name) + 1); read_current_zone();
    printf("settings: zone %s -> %s\n", name, zl); set_note("TIME ZONE CHANGED");
}
static const char *page_names[SM_PAGES] = { "DATE & TIME", "NETWORK", "ABOUT" };
static void line(int y, const char *label, const char *value) { caldera_gfx_text(&s, SIDE + 12, y, label, 1, 1, CAL_ASH); caldera_gfx_text(&s, SIDE + 130, y, value, 1, 0, CAL_FUMAROLE); }
static void udec(char *o, uint64_t v) { char t[24]; int n = 0, k = 0; do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k) o[n++] = t[--k]; o[n] = 0; }
static void draw(void) {
    s.px = pix;
    caldera_gfx_fill(&s, 0, 0, PW, PH, 0x0E1012u);
    caldera_gfx_fill(&s, 0, 0, SIDE, PH, 0x121416u); caldera_gfx_vline(&s, SIDE, 0, PH, 0x2C2420u);
    caldera_gfx_text(&s, 12, 10, "SETTINGS", 1, 2, CAL_ASH);
    for (int i = 0; i < SM_PAGES; ++i) {
        int y = 30 + i * 22;
        if (i == sm.page) { caldera_gfx_fill(&s, 0, y, SIDE, 20, 0x2A1C14u); caldera_gfx_fill(&s, 0, y, 2, 20, CAL_EMBER); }
        caldera_gfx_text(&s, 14, y + 6, page_names[i], 1, 0, i == sm.page ? CAL_FUMAROLE : CAL_ASH);
    }
    char buf[64];
    if (sm.page == SM_PAGE_TIME) {
        char when[20], zl[40]; time_info(when, zl);
        caldera_gfx_text(&s, SIDE + 12, 14, "LOCAL TIME", 1, 1, CAL_ASH); caldera_gfx_text(&s, SIDE + 12, 28, when, 2, 1, CAL_FUMAROLE);
        caldera_gfx_text(&s, SIDE + 12, 56, zl, 1, 0, CAL_EMBER);
        line(74, "SAVED ZONE", current_zone);
        caldera_gfx_text(&s, SIDE + 12, 100, "TIME ZONE", 1, 1, CAL_ASH);
        int n = 0; const char *p0 = "FILTER: "; for (; p0[n]; ++n) buf[n] = p0[n]; for (int i = 0; i < sm.flen; ++i) buf[n++] = sm.filter[i]; buf[n++] = '_'; buf[n] = 0;
        caldera_gfx_text(&s, SIDE + 12, 120, buf, 1, 0, CAL_FUMAROLE); caldera_gfx_text(&s, SIDE + 190, 120, "TYPE TO FILTER - ENTER APPLIES", 1, 0, 0x4A4E52u);
        caldera_gfx_hline(&s, SIDE + 8, ZY - 4, PW - SIDE - 16, 0x2C2420u);
        gl_t *l = &sm.list;
        for (int i = 0; i < ZROWS; ++i) {
            int r = l->top + i; if (r >= sm.nshown) break; int y = gl_row_y(l, r);
            if (r == l->sel) { caldera_gfx_fill(&s, SIDE + 8, y, PW - SIDE - 28, ZROW_H, 0x2A1C14u); caldera_gfx_fill(&s, SIDE + 8, y, 2, ZROW_H, CAL_EMBER); }
            caldera_gfx_text(&s, SIDE + 16, y + 3, sm.zone[sm.shown[r]], 1, 0, strcmp(sm.zone[sm.shown[r]], current_zone) == 0 ? CAL_EMBER : CAL_FUMAROLE);
        }
        { int off, len, track = ZROWS * ZROW_H; gl_thumb(l, track, &off, &len); caldera_gfx_fill(&s, PW - 14, ZY, 8, track, 0x15181Bu); if (l->n > l->rows) caldera_gfx_fill(&s, PW - 14, ZY + off, 8, len, 0x4A4E52u); }
        if (!sm.nshown) caldera_gfx_text(&s, SIDE + 16, ZY + 4, "NO ZONE MATCHES", 1, 0, CAL_ASH);
    } else if (sm.page == SM_PAGE_NETWORK) {
        caldera_gfx_text(&s, SIDE + 12, 14, "NETWORK", 2, 1, CAL_FUMAROLE);
        caldera_net6_info ni; int64_t r = sys_netinfo6(&ni);
        if (r < 0) caldera_gfx_text(&s, SIDE + 12, 50, r == CALDERA_E_PERM ? "THIS APP MAY NOT USE THE NETWORK" : "NO NETWORK: THE DESKTOP SESSION DOES NOT START IT YET", 1, 0, CAL_EMBER);
        else {
            format_ipv6(ni.link_local, buf); line(50, "LINK-LOCAL IPV6", buf);
            if (ni.have_global) { format_ipv6(ni.global, buf); line(70, "GLOBAL IPV6", buf); } else line(70, "GLOBAL IPV6", "NONE YET");
            if (ni.have_router) { format_ipv6(ni.router, buf); line(90, "ROUTER", buf); } else line(90, "ROUTER", "NONE SEEN");
            caldera_gfx_text(&s, SIDE + 12, 130, "IPV4 SETTINGS ARE NOT SHOWN YET", 1, 0, 0x4A4E52u);
        }
    } else {
        caldera_gfx_text(&s, SIDE + 12, 14, "ABOUT CALDERA", 2, 1, CAL_FUMAROLE);
        caldera_sysinfo si; if (sys_sysinfo(&si) == 0) {
            char t[40];
            line(50, "SYSTEM", "CALDERA OS - AARCH64");
            { char hn[28] = "NOT SET"; int64_t hfd = sys_open("/ETC/HOSTNAME", CALDERA_O_RDONLY); if (hfd >= 0) { int64_t hn_n = sys_read((int)hfd, hn, 24); sys_close((int)hfd); if (hn_n > 0) { while (hn_n > 0 && (hn[hn_n - 1] == '\n' || hn[hn_n - 1] == '\r')) --hn_n; hn[hn_n] = 0; for (int q = 0; hn[q]; ++q) if (hn[q] >= 'a' && hn[q] <= 'z') hn[q] = (char)(hn[q] - 32); } } line(170, "COMPUTER NAME", hn); }
            udec(buf, si.abi_version); line(70, "ABI VERSION", buf);
            sm_fmt_uptime(si.uptime_ms, buf); line(90, "UPTIME", buf);
            fm_format_size((uint32_t)(si.mem_total > 0xFFFFFFFFull ? 0xFFFFFFFFu : si.mem_total), t); int n = 0; for (; t[n]; ++n) buf[n] = t[n]; memcpy(buf + n, " TOTAL, ", 9); n += 8;
            fm_format_size((uint32_t)(si.mem_free > 0xFFFFFFFFull ? 0xFFFFFFFFu : si.mem_free), t); for (int i = 0; t[i]; ++i) buf[n++] = t[i]; memcpy(buf + n, " FREE", 6); line(110, "MEMORY", buf);
            n = 0; udec(buf, si.procs_used); n = (int)strlen(buf); memcpy(buf + n, " OF ", 5); n += 4; udec(buf + n, si.procs_max); line(130, "PROCESSES", buf);
            n = 0; udec(buf, si.screen_w); n = (int)strlen(buf); buf[n++] = ' '; buf[n++] = 'X'; buf[n++] = ' '; udec(buf + n, si.screen_h); line(150, "SCREEN", buf);
        } else caldera_gfx_text(&s, SIDE + 12, 50, "SYSTEM INFORMATION UNAVAILABLE", 1, 0, CAL_EMBER);
    }
    if (note[0]) caldera_gfx_text(&s, SIDE + 12, PH - 16, note, 1, 0, CAL_EMBER);
}
static void set_page(int p) { sm_set_page(&sm, p); set_note(0); printf("settings: page %d\n", sm.page); }
int main(void) {
    int64_t id = sys_window(CALDERA_WIN_CREATE, PW, PH, (uint64_t)"SETTINGS");
    if (id <= 0) { printf("settings: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t m = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0);
    if (m <= 0) { printf("settings: could not map the picture\n"); return 1; }
    pix = (uint32_t *)(uintptr_t)m;
    sm_init(&sm, ZROWS, ZROW_H, ZY); read_current_zone(); walk("/ETC/ZONEINFO", "", 0); sm_sort_zones(&sm, current_zone);
    printf("settings: window %d open, %d zones, saved zone %s\n", (int)id, sm.nz, current_zone);
    int dirty = 1, last_row = -1; int64_t last_click = -10000, last_draw = 0;
    for (;;) {
        caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, dirty ? 0 : 200)) == 1) {
            if (e.kind == CALDERA_WINEV_CLOSE) { printf("settings: close requested\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0; }
            if (e.kind == CALDERA_WINEV_SCROLL && sm.page == SM_PAGE_TIME) { gl_scroll(&sm.list, -e.button_or_key * 3); dirty = 1; }
            else if (e.kind == CALDERA_WINEV_DOWN && e.button_or_key == 0) {
                if (e.x < SIDE && e.y >= 30 && e.y < 30 + SM_PAGES * 22) { set_page((e.y - 30) / 22); dirty = 1; }
                else if (sm.page == SM_PAGE_TIME && e.x >= SIDE) {
                    int row = gl_hit(&sm.list, e.y); int64_t now = sys_time();
                    if (row >= 0 && e.x < PW - 16) { gl_select(&sm.list, row); dirty = 1; if (row == last_row && now - last_click < 450) { apply_zone(); last_row = -1; } else { last_row = row; last_click = now; } }
                }
            } else if (e.kind == CALDERA_WINEV_KEY) {
                int k = e.button_or_key; dirty = 1;
                if (k == INPUT_KEY_F1) set_page(SM_PAGE_TIME); else if (k == INPUT_KEY_F1 + 1) set_page(SM_PAGE_NETWORK); else if (k == INPUT_KEY_F1 + 2) set_page(SM_PAGE_ABOUT);
                else if (sm.page == SM_PAGE_TIME) {
                    if (k == INPUT_KEY_UP) gl_move(&sm.list, -1); else if (k == INPUT_KEY_DOWN) gl_move(&sm.list, 1);
                    else if (k == INPUT_KEY_PGUP) gl_move(&sm.list, -ZROWS); else if (k == INPUT_KEY_PGDN) gl_move(&sm.list, ZROWS);
                    else if (k == '\n') apply_zone();
                    else if (k == 27) sm_filter_clear(&sm);
                    else if (!sm_filter_key(&sm, k)) dirty = 0;
                    else set_note(0);
                } else dirty = 0;
            }
        }
        if (r < 0) { printf("settings: window closed, exiting\n"); return 0; }
        int64_t now = sys_time();
        if (dirty || now - last_draw >= 900) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); dirty = 0; last_draw = now; }
    }
}
