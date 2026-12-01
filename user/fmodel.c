#include "fmodel.h"
static int slen(const char *s) { int n = 0; while (s[n]) ++n; return n; }
static void scopy(char *d, const char *s, int cap) { int i = 0; for (; s[i] && i + 1 < cap; ++i) d[i] = s[i]; d[i] = 0; }
static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int cmp_ci(const char *a, const char *b) { while (*a && *b && lc(*a) == lc(*b)) { ++a; ++b; } return lc((unsigned char)*a) - lc((unsigned char)*b); }
void fm_init(fm_t *m, int rows, int row_h, int y0) {
    unsigned char *z = (unsigned char *)m; for (unsigned i = 0; i < sizeof *m; ++i) z[i] = 0;
    m->path[0] = '/'; gl_init(&m->list, rows, row_h, y0);
}
void fm_set_path(fm_t *m, const char *path) {
    int n = 0; m->path[n++] = '/';
    for (const char *p = path; *p && n + 1 < FM_PATH; ) {                                          /* squeeze repeated slashes, drop a trailing one */
        while (*p == '/') ++p;
        if (!*p) break;
        if (n > 1) m->path[n++] = '/';
        while (*p && *p != '/' && n + 1 < FM_PATH) m->path[n++] = *p++;
    }
    m->path[n] = 0; m->n = 0; m->truncated = 0; gl_set_count(&m->list, 0); m->list.sel = -1; m->list.top = 0; fm_edit_cancel(m); m->confirm_delete = 0;
}
int fm_add(fm_t *m, const char *name, int is_dir, uint32_t size, int64_t mtime) {
    if (!name[0] || (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2])))) return 0;
    if (m->n >= FM_MAX) { m->truncated = 1; return 0; }
    fm_entry *e = &m->e[m->n++]; scopy(e->name, name, FM_NAME); e->is_dir = is_dir != 0; e->size = size; e->mtime = mtime;
    return 1;
}
void fm_sort(fm_t *m, const char *keep) {
    for (int i = 1; i < m->n; ++i) {                                                                 /* insertion sort: stable, fine for FM_MAX entries */
        fm_entry t = m->e[i]; int j = i - 1;
        while (j >= 0 && (m->e[j].is_dir < t.is_dir || (m->e[j].is_dir == t.is_dir && cmp_ci(m->e[j].name, t.name) > 0))) { m->e[j + 1] = m->e[j]; --j; }
        m->e[j + 1] = t;
    }
    gl_set_count(&m->list, m->n);
    int pick = 0;
    if (keep) for (int i = 0; i < m->n; ++i) if (!cmp_ci(m->e[i].name, keep)) { pick = i; break; }
    gl_select(&m->list, pick);
    m->confirm_delete = 0;
}
int fm_child_path(const fm_t *m, const char *name, char *out, int cap) {
    int n = slen(m->path), k = slen(name);
    if (n + (n > 1) + k + 1 > cap) return 0;
    for (int i = 0; i < n; ++i) out[i] = m->path[i];
    if (n > 1) out[n++] = '/';
    for (int i = 0; i <= k; ++i) out[n + i] = name[i];
    return 1;
}
int fm_parent_path(const fm_t *m, char *out, int cap) {
    int n = slen(m->path); if (n + 1 > cap) return 0;
    for (int i = 0; i <= n; ++i) out[i] = m->path[i];
    while (n > 1 && out[n - 1] != '/') --n;
    if (n > 1) --n;
    out[n] = 0; if (n == 0) { out[0] = '/'; out[1] = 0; }
    return 1;
}
const fm_entry *fm_selected(const fm_t *m) { return m->list.sel >= 0 && m->list.sel < m->n ? &m->e[m->list.sel] : 0; }
int fm_edit_begin(fm_t *m, int mode) {
    if (mode == FM_EDIT_RENAME) { const fm_entry *s = fm_selected(m); if (!s) return 0; scopy(m->edit, s->name, FM_NAME); m->edit_len = slen(m->edit); }
    else if (mode == FM_EDIT_NEWDIR) { m->edit[0] = 0; m->edit_len = 0; }
    else return 0;
    m->edit_mode = mode; m->confirm_delete = 0; return 1;
}
static int legal_char(int c) { return c >= 0x20 && c <= 0x7E && c != '"' && c != '*' && c != '/' && c != ':' && c != '<' && c != '>' && c != '?' && c != '\\' && c != '|'; }
int fm_edit_key(fm_t *m, int key) {
    if (!m->edit_mode) return 0;
    if (key == 8 || key == 127) { if (m->edit_len > 0) { m->edit[--m->edit_len] = 0; return 1; } return 0; }
    if (!legal_char(key) || m->edit_len + 1 >= FM_NAME) return 0;
    m->edit[m->edit_len++] = (char)key; m->edit[m->edit_len] = 0; return 1;
}
int fm_edit_valid(const fm_t *m) {
    if (!m->edit_mode || m->edit_len == 0) return 0;
    const char *s = m->edit;
    if (s[0] == '.' && (!s[1] || (s[1] == '.' && !s[2]))) return 0;
    if (s[m->edit_len - 1] == ' ' || s[m->edit_len - 1] == '.') return 0;
    const fm_entry *sel = m->edit_mode == FM_EDIT_RENAME ? fm_selected(m) : 0;
    for (int i = 0; i < m->n; ++i) if (!cmp_ci(m->e[i].name, s) && &m->e[i] != sel) return 0;       /* a rename may change only the letter case of the same entry */
    return 1;
}
void fm_edit_cancel(fm_t *m) { m->edit_mode = 0; m->edit_len = 0; m->edit[0] = 0; }
int fm_ask_delete(fm_t *m) {
    if (!fm_selected(m)) return 0;
    if (m->confirm_delete) { m->confirm_delete = 0; return 2; }
    m->confirm_delete = 1; return 1;
}
void fm_format_size(uint32_t size, char out[12]) {
    char t[16]; int n = 0; const char *unit; uint32_t whole, tenth = 0;
    if (size < 1024) { whole = size; unit = " B"; }
    else if (size < 1024u * 1024u) { whole = size / 1024; tenth = (size % 1024) * 10 / 1024; unit = " KB"; }
    else { whole = size / (1024u * 1024u); tenth = (size % (1024u * 1024u)) * 10 / (1024u * 1024u); unit = " MB"; }
    char d[12]; int k = 0; if (!whole) d[k++] = '0'; while (whole) { d[k++] = (char)('0' + whole % 10); whole /= 10; } while (k) t[n++] = d[--k];
    if (unit[1] != 'B' || unit[2]) { t[n++] = '.'; t[n++] = (char)('0' + tenth); }
    for (int i = 0; unit[i]; ++i) t[n++] = unit[i];
    t[n] = 0; for (int i = 0; i <= n; ++i) out[i] = t[i];
}
