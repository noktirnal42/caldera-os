#include "smodel.h"
static int slen(const char *s) { int n = 0; while (s[n]) ++n; return n; }
static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int cmp_ci(const char *a, const char *b) { while (*a && *b && lc(*a) == lc(*b)) { ++a; ++b; } return lc((unsigned char)*a) - lc((unsigned char)*b); }
static int contains_ci(const char *hay, const char *needle) {
    int n = slen(needle); if (!n) return 1;
    for (int i = 0; hay[i]; ++i) { int k = 0; while (k < n && hay[i + k] && lc(hay[i + k]) == lc(needle[k])) ++k; if (k == n) return 1; }
    return 0;
}
void sm_init(sm_t *m, int rows, int row_h, int y0) { unsigned char *z = (unsigned char *)m; for (unsigned i = 0; i < sizeof *m; ++i) z[i] = 0; gl_init(&m->list, rows, row_h, y0); }
int sm_add_zone(sm_t *m, const char *name) {
    int n = slen(name); if (!n || n >= SM_ZONE_NAME || m->nz >= SM_ZONES) return 0;
    for (int i = 0; i < m->nz; ++i) if (!cmp_ci(m->zone[i], name)) return 0;
    for (int i = 0; i <= n; ++i) m->zone[m->nz][i] = name[i];
    ++m->nz; return 1;
}
static void rebuild(sm_t *m, const char *select) {
    m->nshown = 0;
    for (int i = 0; i < m->nz; ++i) if (contains_ci(m->zone[i], m->filter)) m->shown[m->nshown++] = i;
    gl_set_count(&m->list, m->nshown);
    int pick = 0;
    if (select) for (int i = 0; i < m->nshown; ++i) if (!cmp_ci(m->zone[m->shown[i]], select)) { pick = i; break; }
    m->list.top = 0; gl_select(&m->list, pick);
}
void sm_sort_zones(sm_t *m, const char *select) {
    for (int i = 1; i < m->nz; ++i) { char t[SM_ZONE_NAME]; for (int k = 0; k < SM_ZONE_NAME; ++k) t[k] = m->zone[i][k]; int j = i - 1;
        while (j >= 0 && cmp_ci(m->zone[j], t) > 0) { for (int k = 0; k < SM_ZONE_NAME; ++k) m->zone[j + 1][k] = m->zone[j][k]; --j; }
        for (int k = 0; k < SM_ZONE_NAME; ++k) m->zone[j + 1][k] = t[k]; }
    rebuild(m, select);
}
int sm_filter_key(sm_t *m, int key) {
    if (key == 8 || key == 127) { if (!m->flen) return 0; m->filter[--m->flen] = 0; rebuild(m, 0); return 1; }
    int ok = (key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9') || key == '/' || key == '_' || key == '-' || key == '+';
    if (!ok || m->flen + 1 >= SM_FILTER) return 0;
    m->filter[m->flen++] = (char)key; m->filter[m->flen] = 0; rebuild(m, 0); return 1;
}
void sm_filter_clear(sm_t *m) { const char *keep = sm_selected_zone(m); char k[SM_ZONE_NAME]; int n = 0; if (keep) { for (; keep[n]; ++n) k[n] = keep[n]; } k[n] = 0; m->flen = 0; m->filter[0] = 0; rebuild(m, n ? k : 0); }
const char *sm_selected_zone(const sm_t *m) { return m->list.sel >= 0 && m->list.sel < m->nshown ? m->zone[m->shown[m->list.sel]] : 0; }
void sm_set_page(sm_t *m, int page) { m->page = page < 0 ? 0 : page >= SM_PAGES ? SM_PAGES - 1 : page; }
void sm_next_page(sm_t *m, int d) { m->page = ((m->page + d) % SM_PAGES + SM_PAGES) % SM_PAGES; }
static int put_num(char *o, int n, uint64_t v, int width) { char t[24]; int k = 0; do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k < width) t[k++] = '0'; while (k) o[n++] = t[--k]; return n; }
void sm_fmt_offset(int32_t off, char out[12]) {
    int n = 0; out[n++] = 'U'; out[n++] = 'T'; out[n++] = 'C';
    if (off == 0) { out[n] = 0; return; }
    uint32_t a = off < 0 ? (uint32_t)(-(int64_t)off) : (uint32_t)off; if (a > 99u * 3600u + 59u * 60u) a = 99u * 3600u + 59u * 60u;           /* absurd offsets are clamped so the text always fits */
    out[n++] = off < 0 ? '-' : '+';
    n = put_num(out, n, a / 3600, 2); out[n++] = ':'; n = put_num(out, n, a % 3600 / 60, 2); out[n] = 0;
}
void sm_fmt_uptime(uint64_t ms, char out[24]) {
    uint64_t s = ms / 1000, d = s / 86400, h = s % 86400 / 3600, mi = s % 3600 / 60, sec = s % 60; int n = 0;
    if (d) { n = put_num(out, n, d, 1); out[n++] = ' '; out[n++] = 'd'; out[n++] = ' '; n = put_num(out, n, h, 2); out[n++] = ' '; out[n++] = 'h'; }
    else if (h) { n = put_num(out, n, h, 1); out[n++] = ' '; out[n++] = 'h'; out[n++] = ' '; n = put_num(out, n, mi, 2); out[n++] = ' '; out[n++] = 'm'; out[n++] = 'i'; out[n++] = 'n'; }
    else if (mi) { n = put_num(out, n, mi, 1); out[n++] = ' '; out[n++] = 'm'; out[n++] = 'i'; out[n++] = 'n'; out[n++] = ' '; n = put_num(out, n, sec, 2); out[n++] = ' '; out[n++] = 's'; }
    else { n = put_num(out, n, sec, 1); out[n++] = ' '; out[n++] = 's'; }
    out[n] = 0;
}
