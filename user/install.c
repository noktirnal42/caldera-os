#include "libc.h"
#include "gui.h"
#include "imodel.h"
#include "fmodel.h"
#include "input_core.h"
/* install: the installer program (CALDERA_CAP_INSTALL; started from the desktop by /ETC/INSTALL.ON). It asks the kernel which disks are blank, lets the person choose one, makes them type ERASE, and then follows
 * the installation the kernel runs in the background (the screens and rules are in imodel.c). Keys: Up/Down choose, Enter continues, Esc goes back; clicks work on the rows and the buttons. Logs "install: ..." lines. */
#define PW 460
#define PH 300
static im_t m; static uint32_t *pix; static caldera_surface s = { 0, PW, PH, PW, 0 };
static int btn_x, btn_y, btn_w, btn_h, back_x, back_y, back_w, back_h;
static void udec(char *o, uint64_t v) { char t[24]; int n = 0, k = 0; do { t[k++] = (char)('0' + v % 10); v /= 10; } while (k < 24 && v); while (k) o[n++] = t[--k]; o[n] = 0; }
static void cat(char *d, const char *a) { size_t n = strlen(d); size_t l = strlen(a); memcpy(d + n, a, l + 1); }
static void button(int x, int y, int w, int h, const char *label, int enabled) {
    caldera_gfx_fill(&s, x, y, w, h, enabled ? 0x2A1C14u : 0x15181Bu); caldera_gfx_rect(&s, x, y, w, h, 1, enabled ? CAL_EMBER : 0x2C2420u);
    caldera_gfx_text(&s, x + (w - caldera_gfx_text_width(label, 1, 0)) / 2, y + (h - 7) / 2, label, 1, 0, enabled ? CAL_FUMAROLE : CAL_ASH);
}
static void draw(void) {
    s.px = pix; char b[96];
    caldera_gfx_fill(&s, 0, 0, PW, PH, 0x0E1012u);
    caldera_gfx_text(&s, 16, 14, "INSTALL CALDERA", 2, 1, CAL_FUMAROLE);
    caldera_gfx_hline(&s, 12, 40, PW - 24, 0x2C2420u);
    btn_w = back_w = 0;
    if (m.screen == IM_SCAN) caldera_gfx_text(&s, 16, 56, "LOOKING FOR BLANK DISKS...", 1, 0, CAL_ASH);
    else if (m.screen == IM_NODISK) {
        caldera_gfx_text(&s, 16, 56, "NO BLANK DISK FOUND", 1, 1, CAL_EMBER);
        caldera_gfx_text(&s, 16, 76, "ATTACH AN EMPTY DISK OF AT LEAST 76 MIB. A DISK THAT HAS ANYTHING ON IT", 1, 0, CAL_ASH);
        caldera_gfx_text(&s, 16, 88, "IS NEVER OFFERED, AND NEITHER IS THE DISK THIS SYSTEM RUNS FROM.", 1, 0, CAL_ASH);
        back_x = 16; back_y = 130; back_w = 110; back_h = 24; button(back_x, back_y, back_w, back_h, "SCAN AGAIN", 1);
    } else if (m.screen == IM_CHOOSE) {
        caldera_gfx_text(&s, 16, 52, "CHOOSE THE DISK TO INSTALL ON", 1, 1, CAL_ASH);
        for (int i = 0; i < m.ndisks; ++i) {
            int y = 72 + i * 24;
            if (i == m.sel) { caldera_gfx_fill(&s, 12, y, PW - 24, 22, 0x2A1C14u); caldera_gfx_fill(&s, 12, y, 2, 22, CAL_EMBER); }
            b[0] = 0; cat(b, "DISK "); char t[24]; udec(t, m.disk_index[i]); cat(b, t); cat(b, "   "); udec(t, m.disk_mib[i]); cat(b, t); cat(b, " MIB   (BLANK)");
            caldera_gfx_text(&s, 24, y + 7, b, 1, 0, i == m.sel ? CAL_FUMAROLE : CAL_ASH);
        }
        caldera_gfx_text(&s, 16, 190, "THE DISK WILL GET A BOOT PARTITION AND A SYSTEM PARTITION HOLDING A COPY OF", 1, 0, CAL_ASH);
        caldera_gfx_text(&s, 16, 202, "THIS RUNNING SYSTEM.  UP/DOWN CHOOSE   ENTER CONTINUE", 1, 0, CAL_ASH);
        btn_x = 16; btn_y = 236; btn_w = 110; btn_h = 24; button(btn_x, btn_y, btn_w, btn_h, "CONTINUE", 1);
        back_x = 136; back_y = 236; back_w = 110; back_h = 24; button(back_x, back_y, back_w, back_h, "SCAN AGAIN", 1);
    } else if (m.screen == IM_CONFIRM) {
        b[0] = 0; cat(b, "ALL DATA ON DISK "); char t[24]; udec(t, m.disk_index[m.sel]); cat(b, t); cat(b, " ("); udec(t, m.disk_mib[m.sel]); cat(b, t); cat(b, " MIB) WILL BE ERASED.");
        caldera_gfx_text(&s, 16, 52, b, 1, 1, CAL_EMBER);
        caldera_gfx_text(&s, 16, 72, "THIS CANNOT BE UNDONE. TO CONTINUE, TYPE  ERASE  AND PRESS ENTER.", 1, 0, CAL_ASH);
        caldera_gfx_fill(&s, 16, 100, 140, 24, 0x15181Bu); caldera_gfx_rect(&s, 16, 100, 140, 24, 1, 0x2C2420u);
        b[0] = 0; cat(b, m.typed); cat(b, "_"); caldera_gfx_text(&s, 24, 108, b, 1, 1, CAL_FUMAROLE);
        btn_x = 16; btn_y = 150; btn_w = 170; btn_h = 24; button(btn_x, btn_y, btn_w, btn_h, "ERASE AND INSTALL", m.ntyped == 5);
        back_x = 196; back_y = 150; back_w = 90; back_h = 24; button(back_x, back_y, back_w, back_h, "BACK", 1);
    } else if (m.screen == IM_RUNNING) {
        caldera_gfx_text(&s, 16, 52, "INSTALLING - DO NOT POWER OFF", 1, 1, CAL_EMBER);
        caldera_gfx_text(&s, 16, 76, im_stage_name(m.stage), 1, 1, CAL_FUMAROLE);
        int pct = im_progress_percent(&m); caldera_gfx_fill(&s, 16, 100, PW - 32, 14, 0x15181Bu); caldera_gfx_rect(&s, 16, 100, PW - 32, 14, 1, 0x2C2420u);
        caldera_gfx_fill(&s, 18, 102, (PW - 36) * pct / 100, 10, CAL_EMBER);
        char t[24]; b[0] = 0; cat(b, "FILES "); udec(t, m.files); cat(b, t); cat(b, "   FOLDERS "); udec(t, m.dirs); cat(b, t); caldera_gfx_text(&s, 16, 126, b, 1, 0, CAL_ASH);
        char sz[16]; fm_format_size(m.bytes > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)m.bytes, sz); b[0] = 0; cat(b, "COPIED "); cat(b, sz); caldera_gfx_text(&s, 16, 140, b, 1, 0, CAL_ASH);
    } else if (m.screen == IM_DONE) {
        caldera_gfx_text(&s, 16, 52, "INSTALLATION COMPLETE", 1, 1, CAL_MINERAL);
        char t[24], sz[16]; b[0] = 0; udec(t, m.files); cat(b, t); cat(b, " FILES, "); fm_format_size(m.bytes > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)m.bytes, sz); cat(b, sz); cat(b, " COPIED; BOTH VOLUMES CHECKED."); caldera_gfx_text(&s, 16, 76, b, 1, 0, CAL_FUMAROLE);
        caldera_gfx_text(&s, 16, 100, "THE NEW DISK HAS AN EFI SYSTEM PARTITION AND A SYSTEM PARTITION.", 1, 0, CAL_ASH);
        caldera_gfx_text(&s, 16, 112, "POWER OFF AND START THE MACHINE FROM IT TO RUN THE INSTALLED SYSTEM.", 1, 0, CAL_ASH);
        caldera_gfx_fill(&s, 16, 130, PW - 32, 14, 0x15181Bu); caldera_gfx_fill(&s, 18, 132, PW - 36, 10, CAL_MINERAL);
    } else {
        caldera_gfx_text(&s, 16, 52, "THE INSTALLATION FAILED", 1, 1, CAL_EMBER);
        b[0] = 0; cat(b, "STEP: "); cat(b, im_stage_name(m.stage)); caldera_gfx_text(&s, 16, 76, b, 1, 0, CAL_FUMAROLE);
        if (m.failed[0]) { b[0] = 0; cat(b, "WHILE HANDLING: "); cat(b, m.failed); caldera_gfx_text(&s, 16, 90, b, 1, 0, CAL_ASH); }
        caldera_gfx_text(&s, 16, 110, "THE DISK MAY BE PARTLY WRITTEN. PRESS ESC TO SCAN AGAIN.", 1, 0, CAL_ASH);
    }
    if (m.note[0]) caldera_gfx_text(&s, 16, PH - 18, m.note, 1, 0, CAL_EMBER);
}
static void talk(void) {                                           /* do what the model asked of the kernel */
    if (m.want == IM_WANT_LIST) {
        caldera_install_disks d; uint32_t idx[IM_MAX_DISKS], mib[IM_MAX_DISKS]; int64_t r = sys_install_list(&d);
        if (r < 0) { printf("install: LIST failed (%d)\n", (int)r); d.count = 0; }
        for (uint32_t i = 0; i < d.count && i < IM_MAX_DISKS; ++i) { idx[i] = d.disk[i].index; mib[i] = d.disk[i].mib; }
        im_set_disks(&m, (int)d.count, idx, mib); printf("install: %d blank disk(s)\n", (int)d.count);
    } else if (m.want == IM_WANT_START) {
        int64_t r = sys_install_start(m.start_index); printf("install: start disk %u -> %d\n", (unsigned)m.start_index, (int)r); im_started(&m, (int)r);
    } else if (m.want == IM_WANT_STATUS) {
        caldera_install_status st; if (sys_install_status(&st) == 0) {
            uint32_t was = m.stage; im_status(&m, st.state, st.stage, st.files, st.dirs, st.bytes, st.error, st.failed);
            if (st.stage != was) printf("install: stage %u (%s)\n", (unsigned)st.stage, im_stage_name(st.stage));
            if (st.state == 2) printf("install: done, %u files, %u folders, %u bytes\n", (unsigned)st.files, (unsigned)st.dirs, (unsigned)st.bytes);
            if (st.state == 3) printf("install: failed at stage %u, error %d, while handling %s\n", (unsigned)st.stage, (int)st.error, st.failed);
        }
    }
}
int main(void) {
    int64_t id = sys_window(CALDERA_WIN_CREATE, PW, PH, (uint64_t)"INSTALL");
    if (id <= 0) { printf("install: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t mp = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0);
    if (mp <= 0) { printf("install: could not map the picture\n"); return 1; }
    pix = (uint32_t *)(uintptr_t)mp; im_init(&m); printf("install: window %d open\n", (int)id);
    int dirty = 1; int64_t last_poll = 0;
    for (;;) {
        { im_t before = m; talk(); if (before.screen != m.screen || before.stage != m.stage || before.files != m.files || before.ndisks != m.ndisks || before.sel != m.sel) dirty = 1; }
        caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, dirty ? 0 : 150)) == 1) {
            if (e.kind == CALDERA_WINEV_CLOSE) {
                if (m.screen == IM_RUNNING) { printf("install: close refused while installing\n"); continue; }
                printf("install: close requested\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0;
            }
            if (e.kind == CALDERA_WINEV_KEY) { if (im_key(&m, e.button_or_key)) dirty = 1; }
            else if (e.kind == CALDERA_WINEV_DOWN && e.button_or_key == 0) {
                if (m.screen == IM_CHOOSE && e.x >= 12 && e.x < PW - 12 && e.y >= 72 && e.y < 72 + m.ndisks * 24) { m.sel = (e.y - 72) / 24; dirty = 1; }
                else if (btn_w && e.x >= btn_x && e.x < btn_x + btn_w && e.y >= btn_y && e.y < btn_y + btn_h) { if (im_key(&m, '\n')) dirty = 1; }
                else if (back_w && e.x >= back_x && e.x < back_x + back_w && e.y >= back_y && e.y < back_y + back_h) { if (im_key(&m, 27)) dirty = 1; }
            }
        }
        if (r < 0) { printf("install: window closed, exiting\n"); return 0; }
        int64_t now = sys_time();
        if (m.screen == IM_RUNNING && now - last_poll >= 250) { last_poll = now; dirty = 1; }
        if (dirty) { draw(); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); dirty = 0; }
        if (m.want == IM_WANT_STATUS) { sys_sleep(100); }
    }
}
