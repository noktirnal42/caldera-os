#ifndef CALDERA_GUILIST_H
#define CALDERA_GUILIST_H
/* Geometry and state of a scrolling, selectable list: what the file manager, settings and other list-shaped apps share. Pure integer code; the app draws the rows itself.
 * `top` is the first visible row, `rows` how many fit, `sel` the selected row (-1 none), `n` the item count. */
typedef struct { int n, rows, top, sel, row_h, y0; } gl_t;
static inline int gl_clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline void gl_init(gl_t *l, int rows, int row_h, int y0) { l->n = 0; l->rows = rows; l->top = 0; l->sel = -1; l->row_h = row_h; l->y0 = y0; }
static inline int gl_max_top(const gl_t *l) { return l->n > l->rows ? l->n - l->rows : 0; }
static inline void gl_set_count(gl_t *l, int n) { l->n = n < 0 ? 0 : n; if (l->sel >= l->n) l->sel = l->n - 1; l->top = gl_clamp(l->top, 0, gl_max_top(l)); }
static inline void gl_scroll(gl_t *l, int delta) { l->top = gl_clamp(l->top + delta, 0, gl_max_top(l)); }
static inline void gl_show(gl_t *l, int row) { if (row < l->top) l->top = row; else if (row >= l->top + l->rows) l->top = row - l->rows + 1; l->top = gl_clamp(l->top, 0, gl_max_top(l)); }
static inline void gl_select(gl_t *l, int row) { if (!l->n) { l->sel = -1; return; } l->sel = gl_clamp(row, 0, l->n - 1); gl_show(l, l->sel); }
static inline void gl_move(gl_t *l, int delta) { gl_select(l, (l->sel < 0 ? (delta > 0 ? -1 : l->n) : l->sel) + delta); }       /* from nothing selected: down picks the first row, up the last */
static inline int gl_hit(const gl_t *l, int y) { if (y < l->y0) return -1; int r = l->top + (y - l->y0) / l->row_h; return (y - l->y0) / l->row_h < l->rows && r < l->n ? r : -1; }     /* row under a window y coordinate, or -1 */
static inline int gl_row_y(const gl_t *l, int row) { return l->y0 + (row - l->top) * l->row_h; }
/* The scrollbar thumb for a track of `track` pixels: its offset and length (the whole track when everything fits). */
static inline void gl_thumb(const gl_t *l, int track, int *off, int *len) {
    if (l->n <= l->rows) { *off = 0; *len = track; return; }
    int t = track * l->rows / l->n; if (t < 8) t = 8; if (t > track) t = track;
    *len = t; *off = (track - t) * l->top / gl_max_top(l);
}
#endif
