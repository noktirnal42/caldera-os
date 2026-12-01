#include "libc.h"
#include "gui.h"
#include "sumodel.h"
#include "smodel.h"
#include "fmodel.h"
#include "input_core.h"
/* setup: the first-run setup assistant (started from the desktop by /ETC/SETUP.ON, which the installer puts on a new system). Pages: Welcome, Time zone (type to filter, Up/Down, Enter chooses), Computer name,
 * Finish. Finishing applies the zone through /BIN/TZ.ELF (which remembers it in /ETC/TZ), saves the name in /ETC/HOSTNAME, removes /ETC/SETUP.ON and leaves /ETC/SETUP.DONE, so it runs once. Esc goes back.
 * Logs "setup: ..." lines for the test harness. */
#define PW 460
#define PH 300
#define ZROWS 8
#define ZY 112
#define ZROW_H 14
static su_t su; static sm_t sm; static uint32_t *pix; static caldera_surface s = { 0, PW, PH, PW, 0 };
static char note2[48];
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
static void cat(char *d, const char *a) { size_t n = strlen(d); memcpy(d + n, a, strlen(a) + 1); }
static void draw(void) {
    s.px = pix; char b[80];
    caldera_gfx_fill(&s, 0, 0, PW, PH, 0x0E1012u);
    caldera_gfx_text(&s, 16, 14, "WELCOME TO CALDERA", 2, 1, CAL_FUMAROLE); caldera_gfx_hline(&s, 12, 40, PW - 24, 0x2C2420u);
    for (int i = 0; i < 4; ++i) caldera_gfx_fill(&s, 16 + i * 22, 46, 18, 3, i <= (su.page > SU_FINISH ? 3 : su.page) ? CAL_EMBER : 0x2C2420u);
    if (su.page == SU_WELCOME) {
        caldera_gfx_text(&s, 16, 70, "LET US SET UP THIS COMPUTER.", 1, 1, CAL_FUMAROLE);
        caldera_gfx_text(&s, 16, 94, "YOU WILL CHOOSE THE TIME ZONE AND A NAME FOR THIS COMPUTER.", 1, 0, CAL_ASH);
        caldera_gfx_text(&s, 16, 106, "NOTHING LEAVES THIS MACHINE: THERE IS NO ACCOUNT TO CREATE.", 1, 0, CAL_ASH);
        caldera_gfx_text(&s, 16, 250, "ENTER CONTINUE", 1, 1, CAL_EMBER);
    } else if (su.page == SU_ZONE) {
        caldera_gfx_text(&s, 16, 62, "TIME ZONE", 1, 1, CAL_ASH);
        b[0] = 0; cat(b, "FILTER: "); cat(b, sm.filter); cat(b, "_"); caldera_gfx_text(&s, 16, 80, b, 1, 0, CAL_FUMAROLE);
        caldera_gfx_text(&s, 16, 94, "TYPE TO FILTER   UP/DOWN CHOOSE   ENTER CONTINUE   ESC BACK", 1, 0, 0x4A4E52u);
        gl_t *l = &sm.list;
        for (int i = 0; i < ZROWS; ++i) {
            int r = l->top + i; if (r >= sm.nshown) break; int y = gl_row_y(l, r);
            if (r == l->sel) { caldera_gfx_fill(&s, 12, y, PW - 24, ZROW_H, 0x2A1C14u); caldera_gfx_fill(&s, 12, y, 2, ZROW_H, CAL_EMBER); }
            caldera_gfx_text(&s, 20, y + 3, sm.zone[sm.shown[r]], 1, 0, r == l->sel ? CAL_FUMAROLE : CAL_ASH);
        }
        if (!sm.nshown) caldera_gfx_text(&s, 20, ZY + 4, "NO ZONE MATCHES", 1, 0, CAL_ASH);
    } else if (su.page == SU_NAMEPAGE) {
        caldera_gfx_text(&s, 16, 62, "COMPUTER NAME", 1, 1, CAL_ASH);
        caldera_gfx_text(&s, 16, 82, "LETTERS, DIGITS AND HYPHENS, UP TO 24 CHARACTERS.", 1, 0, CAL_ASH);
        caldera_gfx_fill(&s, 16, 104, 220, 24, 0x15181Bu); caldera_gfx_rect(&s, 16, 104, 220, 24, 1, 0x2C2420u);
        b[0] = 0; cat(b, su.name); cat(b, "_"); caldera_gfx_text(&s, 24, 112, b, 1, 1, CAL_FUMAROLE);
        caldera_gfx_text(&s, 16, 250, "ENTER CONTINUE   ESC BACK", 1, 1, CAL_EMBER);
    } else if (su.page == SU_FINISH) {
        caldera_gfx_text(&s, 16, 62, "READY", 1, 1, CAL_MINERAL);
        const char *z = sm_selected_zone(&sm); b[0] = 0; cat(b, "TIME ZONE:  "); cat(b, z ? z : "UTC"); caldera_gfx_text(&s, 16, 88, b, 1, 0, CAL_FUMAROLE);
        b[0] = 0; cat(b, "NAME:       "); cat(b, su.name); caldera_gfx_text(&s, 16, 104, b, 1, 0, CAL_FUMAROLE);
        caldera_gfx_text(&s, 16, 250, su.want_apply ? "SAVING..." : "ENTER FINISH   ESC BACK", 1, 1, CAL_EMBER);
    } else {
        caldera_gfx_text(&s, 16, 62, "ALL SET", 1, 1, CAL_MINERAL);
        caldera_gfx_text(&s, 16, 88, "THE SETTINGS WERE SAVED. YOU CAN CHANGE THEM LATER IN SETTINGS.", 1, 0, CAL_FUMAROLE);
        caldera_gfx_text(&s, 16, 104, "THIS ASSISTANT WILL NOT RUN AGAIN.", 1, 0, CAL_ASH);
        caldera_gfx_fill(&s, 16, 130, PW - 32, 14, 0x15181Bu); caldera_gfx_fill(&s, 18, 132, PW - 36, 10, CAL_MINERAL);
    }
    if (su.note[0]) caldera_gfx_text(&s, 16, PH - 18, su.note, 1, 0, CAL_EMBER); else if (note2[0]) caldera_gfx_text(&s, 16, PH - 18, note2, 1, 0, CAL_EMBER);
}
static int write_file(const char *path, const char *text) {
    int64_t fd = sys_open(path, CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (fd < 0) return -1;
    size_t n = strlen(text); int64_t w = sys_write((int)fd, text, n); sys_close((int)fd); return w == (int64_t)n ? 0 : -1;
}
static int apply(void) {
    const char *z = sm_selected_zone(&sm); int ok = 1;
    if (z) {
        char name[SM_ZONE_NAME]; memcpy(name, z, strlen(z) + 1); char *args[] = { "tz", name, 0 };
        int64_t pid = sys_spawn("/BIN/TZ.ELF", args, CALDERA_CAP_TIME), status = -1; if (pid > 0) sys_wait((uint64_t)pid, &status);
        if (pid <= 0 || status != 0) ok = 0;
    }
    char line[SU_NAME + 2]; memcpy(line, su.name, strlen(su.name)); line[strlen(su.name)] = '\n'; line[strlen(su.name) + 1] = 0;
    if (write_file("/ETC/HOSTNAME", line) != 0) ok = 0;
    if (ok) { write_file("/ETC/SETUP.DONE", "done\n"); sys_unlink("/ETC/SETUP.ON"); }
    printf("setup: applied zone %s name %s -> %s\n", z ? z : "(none)", su.name, ok ? "ok" : "FAILED");
    return ok;
}
int main(void) {
    int64_t id = sys_window(CALDERA_WIN_CREATE, PW, PH, (uint64_t)"SETUP");
    if (id <= 0) { printf("setup: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t mp = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0); if (mp <= 0) { printf("setup: could not map the picture\n"); return 1; }
    pix = (uint32_t *)(uintptr_t)mp; su_init(&su); sm_init(&sm, ZROWS, ZROW_H, ZY); walk("/ETC/ZONEINFO", "", 0); sm_sort_zones(&sm, "UTC");
    printf("setup: window %d open, %d zones\n", (int)id, sm.nz);
    int dirty = 1;
    for (;;) {
        caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, dirty ? 0 : 300)) == 1) {
            if (e.kind == CALDERA_WINEV_CLOSE) { printf("setup: close requested\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0; }
            if (e.kind == CALDERA_WINEV_SCROLL && su.page == SU_ZONE) { gl_scroll(&sm.list, -e.button_or_key * 3); dirty = 1; }
            else if (e.kind == CALDERA_WINEV_KEY) {
                int k = e.button_or_key; int before = su.page;
                if (su.page == SU_ZONE && k != '\n' && k != 27) {
                    if (k == INPUT_KEY_UP) gl_move(&sm.list, -1); else if (k == INPUT_KEY_DOWN) gl_move(&sm.list, 1);
                    else if (k == INPUT_KEY_PGUP) gl_move(&sm.list, -ZROWS); else if (k == INPUT_KEY_PGDN) gl_move(&sm.list, ZROWS); else sm_filter_key(&sm, k);
                    dirty = 1;
                } else if (su_key(&su, k)) dirty = 1;
                if (su.page != before) printf("setup: page %d\n", su.page);
                if (su.want_apply) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); int ok = apply(); su_applied(&su, ok); printf("setup: page %d\n", su.page); dirty = 1; }
            }
        }
        if (r < 0) { printf("setup: window closed, exiting\n"); return 0; }
        if (dirty) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); dirty = 0; }
    }
}
