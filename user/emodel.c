#include "emodel.h"
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
void em_init(em_t *e) { unsigned char *z = (unsigned char *)e; for (unsigned i = 0; i < sizeof *e; ++i) z[i] = 0; e->cap = EM_MAX; e->want = -1; }
int em_lines(const em_t *e) { int n = 1; for (int i = 0; i < e->len; ++i) n += e->buf[i] == '\n'; return n; }
int em_line_of(const em_t *e, int pos) { int n = 0; for (int i = 0; i < pos && i < e->len; ++i) n += e->buf[i] == '\n'; return n; }
int em_line_start(const em_t *e, int line) {
    if (line <= 0) return 0;
    int seen = 0;
    for (int i = 0; i < e->len; ++i) if (e->buf[i] == '\n' && ++seen == line) return i + 1;
    int last = e->len; while (last > 0 && e->buf[last - 1] != '\n') --last; return last;       /* beyond the last line: the start of the last line */
}
int em_line_len(const em_t *e, int line) { int s = em_line_start(e, line), n = 0; while (s + n < e->len && e->buf[s + n] != '\n') ++n; return n; }
void em_cursor_pos(const em_t *e, int *line, int *col) { int l = em_line_of(e, e->cur); if (line) *line = l; if (col) *col = e->cur - em_line_start(e, l); }
void em_load(em_t *e, const char *d, int n) {
    int cap = e->cap; em_init(e); e->cap = cap; int col = 0;
    for (int i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)d[i];
        if (c == '\r') { if (i + 1 < n && d[i + 1] == '\n') continue; c = '\n'; }
        if (c == '\t') { int sp = 4 - col % 4; ++e->tabs_converted; for (int k = 0; k < sp && e->len < e->cap; ++k) { e->buf[e->len++] = ' '; ++col; } continue; }
        if (c != '\n' && (c < 0x20 || c > 0x7E)) { c = '?'; ++e->replaced; }
        if (e->len >= e->cap) break;
        e->buf[e->len++] = (char)c; col = c == '\n' ? 0 : col + 1;
    }
}
static void vertical_reset(em_t *e) { e->want = -1; }
int em_insert(em_t *e, int ch) {
    if (!(ch == '\n' || (ch >= 0x20 && ch <= 0x7E)) || e->len >= e->cap) return 0;
    for (int i = e->len; i > e->cur; --i) e->buf[i] = e->buf[i - 1];
    e->buf[e->cur++] = (char)ch; ++e->len; e->dirty = 1; vertical_reset(e); return 1;
}
int em_backspace(em_t *e) { if (e->cur == 0) return 0; for (int i = e->cur; i < e->len; ++i) e->buf[i - 1] = e->buf[i]; --e->cur; --e->len; e->dirty = 1; vertical_reset(e); return 1; }
int em_delete(em_t *e) { if (e->cur >= e->len) return 0; for (int i = e->cur + 1; i < e->len; ++i) e->buf[i - 1] = e->buf[i]; --e->len; e->dirty = 1; vertical_reset(e); return 1; }
void em_left(em_t *e) { if (e->cur > 0) --e->cur; vertical_reset(e); }
void em_right(em_t *e) { if (e->cur < e->len) ++e->cur; vertical_reset(e); }
void em_home(em_t *e) { int l, c; em_cursor_pos(e, &l, &c); e->cur -= c; vertical_reset(e); }
void em_end(em_t *e) { int l, c; em_cursor_pos(e, &l, &c); e->cur = em_line_start(e, l) + em_line_len(e, l); vertical_reset(e); }
void em_page(em_t *e, int lines) {
    int l, c; em_cursor_pos(e, &l, &c); if (e->want < 0) e->want = c;
    int target = clampi(l + lines, 0, em_lines(e) - 1);
    int len = em_line_len(e, target); e->cur = em_line_start(e, target) + (e->want < len ? e->want : len);
}
void em_up(em_t *e) { em_page(e, -1); }
void em_down(em_t *e) { em_page(e, 1); }
void em_text_start(em_t *e) { e->cur = 0; vertical_reset(e); }
void em_text_end(em_t *e) { e->cur = e->len; vertical_reset(e); }
void em_set_cursor(em_t *e, int line, int col) {
    line = clampi(line, 0, em_lines(e) - 1); int len = em_line_len(e, line);
    e->cur = em_line_start(e, line) + clampi(col, 0, len); vertical_reset(e);
}
void em_scroll_to_cursor(em_t *e, int rows, int cols) {
    int l, c; em_cursor_pos(e, &l, &c);
    if (l < e->top) e->top = l; else if (l >= e->top + rows) e->top = l - rows + 1;
    if (c < e->left) e->left = c; else if (c >= e->left + cols) e->left = c - cols + 1;
}
void em_scroll(em_t *e, int delta, int rows) { (void)rows; e->top = clampi(e->top + delta, 0, em_lines(e) - 1); }
