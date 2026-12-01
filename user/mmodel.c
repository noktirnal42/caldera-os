#include "mmodel.h"
static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int cmp_ci(const char *a, const char *b) { while (*a && *b && lc(*a) == lc(*b)) { ++a; ++b; } return lc((unsigned char)*a) - lc((unsigned char)*b); }
void mm_init(mm_t *m, int rows, int row_h, int y0) { unsigned char *z = (unsigned char *)m; for (unsigned i = 0; i < sizeof *m; ++i) z[i] = 0; gl_init(&m->list, rows, row_h, y0); }
void mm_begin(mm_t *m) { const mm_proc *s = mm_selected(m); if (s) m->sel_pid = s->pid; m->n = 0; }
int mm_add(mm_t *m, uint32_t pid, uint32_t ppid, uint32_t state, uint32_t caps, uint64_t mem, const char *name) {
    if (m->n >= MM_MAX) return 0;
    mm_proc *p = &m->p[m->n++]; p->pid = pid; p->ppid = ppid; p->state = state; p->caps = caps; p->mem = mem;
    int i = 0; for (; name && name[i] && i < 23; ++i) p->name[i] = name[i]; p->name[i] = 0; return 1;
}
static int before(const mm_t *m, const mm_proc *a, const mm_proc *b) {                                   /* strictly ahead of b in the current order; ties fall back to the pid so the order is total */
    int c = 0;
    if (m->sort == MM_SORT_MEM) c = a->mem > b->mem ? -1 : a->mem < b->mem ? 1 : 0;                       /* biggest first */
    else if (m->sort == MM_SORT_NAME) c = cmp_ci(a->name, b->name);
    else if (m->sort == MM_SORT_STATE) c = a->state < b->state ? -1 : a->state > b->state ? 1 : 0;
    if (c) return c < 0;
    return a->pid < b->pid;
}
static void sort_keep(mm_t *m, uint32_t keep, int have) {
    for (int i = 1; i < m->n; ++i) { mm_proc t = m->p[i]; int j = i - 1; while (j >= 0 && before(m, &t, &m->p[j])) { m->p[j + 1] = m->p[j]; --j; } m->p[j + 1] = t; }
    gl_set_count(&m->list, m->n);
    int pick = 0; if (have) for (int i = 0; i < m->n; ++i) if (m->p[i].pid == keep) { pick = i; break; }
    gl_select(&m->list, pick);
}
void mm_end(mm_t *m) { sort_keep(m, m->sel_pid, m->sel_pid != 0); const mm_proc *s = mm_selected(m); m->sel_pid = s ? s->pid : 0; }
void mm_set_sort(mm_t *m, int sort) { if (sort < 0 || sort >= MM_SORTS) return; const mm_proc *s = mm_selected(m); uint32_t k = s ? s->pid : 0; m->sort = sort; sort_keep(m, k, s != 0); }
void mm_select_pid(mm_t *m, uint32_t pid) { for (int i = 0; i < m->n; ++i) if (m->p[i].pid == pid) { gl_select(&m->list, i); m->sel_pid = pid; return; } }
const mm_proc *mm_selected(const mm_t *m) { return m->list.sel >= 0 && m->list.sel < m->n ? &m->p[m->list.sel] : 0; }
const char *mm_state_text(uint32_t s) { return s == 1 ? "run" : s == 2 ? "done" : s == 3 ? "fault" : s == 4 ? "killed" : "?"; }
int mm_percent(uint64_t part, uint64_t whole) { if (!whole) return 0; if (part >= whole) return 100; uint64_t q = part * 100 / whole; if (part > (~0ull) / 100) q = part / (whole / 100 ? whole / 100 : 1); return (int)(q > 100 ? 100 : q); }
void mm_caps_text(uint32_t caps, char out[16]) {
    static const char letters[] = "DSNBTG"; static const uint32_t bits[] = { 1, 2, 4, 8, 16, 32 };                 /* debug, spawn, net, boot, time, gui */
    int n = 0; for (int i = 0; i < 6; ++i) out[n++] = (caps & bits[i]) ? letters[i] : '-';
    out[n++] = (caps & 64) ? 'H' : '-'; out[n] = 0;                                                       /* H: shell */
}
