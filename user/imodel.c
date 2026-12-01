#include "imodel.h"
#include "input_core.h"
static void zero(void *p, int n) { char *c = p; for (int i = 0; i < n; ++i) c[i] = 0; }
static void set_note(im_t *m, const char *s) { int i = 0; for (; s && s[i] && i < 63; ++i) m->note[i] = s[i]; m->note[i] = 0; }
void im_init(im_t *m) { zero(m, (int)sizeof *m); m->screen = IM_SCAN; m->want = IM_WANT_LIST; }
void im_set_disks(im_t *m, int n, const uint32_t *index, const uint32_t *mib) {
    if (n > IM_MAX_DISKS) n = IM_MAX_DISKS;
    m->ndisks = n; for (int i = 0; i < n; ++i) { m->disk_index[i] = index[i]; m->disk_mib[i] = mib[i]; }
    if (m->sel >= n) m->sel = 0;
    m->screen = n ? IM_CHOOSE : IM_NODISK; m->want = IM_WANT_NONE;
}
int im_key(im_t *m, int key) {
    if (m->screen == IM_NODISK || m->screen == IM_FAILED || m->screen == IM_DONE) {
        if (key == 27 && m->screen != IM_DONE) { m->screen = IM_SCAN; m->want = IM_WANT_LIST; set_note(m, ""); return 1; }
        return 0;
    }
    if (m->screen == IM_CHOOSE) {
        if (key == INPUT_KEY_UP) { if (m->sel > 0) { --m->sel; return 1; } return 0; }
        if (key == INPUT_KEY_DOWN) { if (m->sel + 1 < m->ndisks) { ++m->sel; return 1; } return 0; }
        if (key == '\n') { m->screen = IM_CONFIRM; m->ntyped = 0; m->typed[0] = 0; set_note(m, ""); return 1; }
        if (key == 27) { m->screen = IM_SCAN; m->want = IM_WANT_LIST; return 1; }
        return 0;
    }
    if (m->screen == IM_CONFIRM) {
        if (key == 27) { m->screen = IM_CHOOSE; m->ntyped = 0; m->typed[0] = 0; return 1; }
        if (key == 8 || key == 127) { if (m->ntyped) { m->typed[--m->ntyped] = 0; return 1; } return 0; }
        if (key == '\n') {
            if (m->ntyped == 5 && m->typed[0] == 'E' && m->typed[1] == 'R' && m->typed[2] == 'A' && m->typed[3] == 'S' && m->typed[4] == 'E') { m->start_index = m->disk_index[m->sel]; m->want = IM_WANT_START; return 1; }
            set_note(m, "TYPE ERASE (CAPITAL LETTERS) TO CONTINUE"); return 1;
        }
        if (key >= 'a' && key <= 'z') key -= 32;
        if (key >= 'A' && key <= 'Z' && m->ntyped < 5) { m->typed[m->ntyped++] = (char)key; m->typed[m->ntyped] = 0; set_note(m, ""); return 1; }
        return 0;
    }
    return 0;
}
void im_started(im_t *m, int rc) {
    m->want = IM_WANT_NONE;
    if (rc == 0) { m->screen = IM_RUNNING; m->want = IM_WANT_STATUS; m->stage = 1; m->files = m->dirs = 0; m->bytes = 0; set_note(m, ""); return; }
    m->screen = IM_CHOOSE; m->ntyped = 0; m->typed[0] = 0;
    set_note(m, rc == -6 ? "THAT DISK IS NO LONGER BLANK: CHOOSE AGAIN" : rc == -5 ? "AN INSTALLATION IS ALREADY RUNNING" : "THE INSTALLATION COULD NOT START");
    m->want = IM_WANT_LIST;
}
void im_status(im_t *m, uint32_t state, uint32_t stage, uint32_t files, uint32_t dirs, uint64_t bytes, int32_t error, const char *failed) {
    if (m->screen != IM_RUNNING) return;
    m->stage = stage; m->files = files; m->dirs = dirs; m->bytes = bytes; m->error = error;
    if (state == 2) { m->screen = IM_DONE; m->want = IM_WANT_NONE; }
    else if (state == 3) { m->screen = IM_FAILED; m->want = IM_WANT_NONE; int i = 0; for (; failed && failed[i] && i < 63; ++i) m->failed[i] = failed[i]; m->failed[i] = 0; }
    else m->want = IM_WANT_STATUS;
}
const char *im_stage_name(uint32_t stage) {
    static const char *const n[] = { "STARTING", "CHECKING THE DISK", "WRITING THE PARTITION TABLE", "FORMATTING", "MOUNTING THE NEW VOLUMES", "COPYING THE BOOT PARTITION", "COPYING THE SYSTEM", "CHECKING THE NEW VOLUMES" };
    return stage < 8 ? n[stage] : "WORKING";
}
int im_progress_percent(const im_t *m) {
    if (m->screen == IM_DONE) return 100;
    static const int p[] = { 0, 5, 10, 15, 25, 30, 60, 95 };
    return m->stage < 8 ? p[m->stage] : 0;
}
