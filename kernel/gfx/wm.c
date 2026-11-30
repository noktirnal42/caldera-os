#include "wm.h"

static void zero(void *p, unsigned n) { unsigned char *b = p; while (n--) *b++ = 0; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int index_of(const wm_t *m, int id) { if (id <= 0) return -1; for (int i = 0; i < WM_MAX_WINDOWS; ++i) if (m->win[i].in_use && m->win[i].id == id) return i; return -1; }
static int order_pos(const wm_t *m, int idx) { for (int p = 0; p < m->count; ++p) if (m->order[p] == idx) return p; return -1; }

void wm_init(wm_t *m, int sw, int sh, int top, int bottom, int title_h) {
    zero(m, sizeof *m);
    m->sw = sw; m->sh = sh; m->top = top; m->bottom = bottom; m->title_h = title_h; m->border = 1; m->next_id = 1;
}

static void clamp_position(const wm_t *m, wm_window *w) {
    int min_x = WM_GRAB - w->w, max_x = m->sw - WM_GRAB;
    int min_y = m->top, max_y = m->sh - m->bottom - m->title_h;                  /* the title bar must stay reachable, and never under a strip */
    w->x = clampi(w->x, min_x, max_x); w->y = clampi(w->y, min_y, max_y < min_y ? min_y : max_y);
}

int wm_add(wm_t *m, int x, int y, int w, int h, const char *title) {
    int idx = -1; for (int i = 0; i < WM_MAX_WINDOWS; ++i) if (!m->win[i].in_use) { idx = i; break; }
    if (idx < 0) return 0;
    wm_window *n = &m->win[idx]; zero(n, sizeof *n);
    n->in_use = 1; n->id = m->next_id++;
    n->w = clampi(w, WM_MIN_W, m->sw > WM_MIN_W ? m->sw : WM_MIN_W); n->h = clampi(h, WM_MIN_H, m->sh > WM_MIN_H ? m->sh : WM_MIN_H);
    n->x = x; n->y = y; clamp_position(m, n);
    for (int i = 0; i < WM_TITLE_MAX - 1 && title && title[i]; ++i) n->title[i] = title[i];
    m->order[m->count++] = idx; m->focus = n->id; ++m->redraws;
    return n->id;
}

int wm_raise(wm_t *m, int id) {
    int idx = index_of(m, id); if (idx < 0) return 0;
    int p = order_pos(m, idx);
    for (int i = p; i + 1 < m->count; ++i) m->order[i] = m->order[i + 1];
    m->order[m->count - 1] = idx;
    if (m->focus != id || p != m->count - 1) ++m->redraws;
    m->focus = id;
    return 1;
}

int wm_remove(wm_t *m, int id) {
    int idx = index_of(m, id); if (idx < 0) return 0;
    int p = order_pos(m, idx);
    for (int i = p; i + 1 < m->count; ++i) m->order[i] = m->order[i + 1];
    --m->count; m->win[idx].in_use = 0;
    if (m->drag != WM_DRAG_NONE && m->drag_id == id) m->drag = WM_DRAG_NONE;
    if (m->focus == id) m->focus = m->count ? m->win[m->order[m->count - 1]].id : 0;
    ++m->redraws;
    return 1;
}

const wm_window *wm_get(const wm_t *m, int id) { int i = index_of(m, id); return i < 0 ? 0 : &m->win[i]; }

int wm_hit(const wm_t *m, int x, int y, wm_zone *zone) {
    if (zone) *zone = WM_ZONE_NONE;
    for (int p = m->count - 1; p >= 0; --p) {
        const wm_window *w = &m->win[m->order[p]];
        if (x < w->x || y < w->y || x >= w->x + w->w || y >= w->y + w->h) continue;
        wm_zone z = WM_ZONE_BODY;
        int bt = m->title_h;
        if (y < w->y + bt) {
            z = WM_ZONE_TITLE;
            int btn = bt - 6; if (btn < 6) btn = 6;
            if (x >= w->x + w->w - (btn + 6) && x < w->x + w->w - 6) z = WM_ZONE_CLOSE;
            else if (x >= w->x + w->w - 2 * (btn + 6) && x < w->x + w->w - (btn + 6)) z = WM_ZONE_MIN;
        } else if (x >= w->x + w->w - 14 && y >= w->y + w->h - 14) z = WM_ZONE_RESIZE;
        if (zone) *zone = z;
        return w->id;
    }
    return 0;
}

int wm_move_to(wm_t *m, int id, int x, int y) {
    int idx = index_of(m, id); if (idx < 0) return 0;
    wm_window *w = &m->win[idx]; int ox = w->x, oy = w->y; w->x = x; w->y = y; clamp_position(m, w);
    if (w->x != ox || w->y != oy) ++m->redraws;
    return 1;
}
int wm_resize_to(wm_t *m, int id, int nw, int nh) {
    int idx = index_of(m, id); if (idx < 0) return 0;
    wm_window *w = &m->win[idx]; int ow = w->w, oh = w->h;
    w->w = clampi(nw, WM_MIN_W, m->sw); w->h = clampi(nh, WM_MIN_H, m->sh - m->top - m->bottom);
    if (w->y + w->h > m->sh - m->bottom && w->y > m->top) { /* keep it above the bottom strip when it grows */ int y = m->sh - m->bottom - w->h; w->y = y < m->top ? m->top : y; }
    clamp_position(m, w);
    if (w->w != ow || w->h != oh) ++m->redraws;
    return 1;
}

int wm_pointer(wm_t *m, wm_event_type type, int x, int y) {
    unsigned before = m->redraws;
    if (type == WM_EV_DOWN) {
        wm_zone z; int id = wm_hit(m, x, y, &z);
        m->drag = WM_DRAG_NONE;
        if (!id) { if (m->focus) { m->focus = 0; ++m->redraws; } return m->redraws != before; }
        wm_raise(m, id);
        const wm_window *w = wm_get(m, id);
        if (z == WM_ZONE_CLOSE) { wm_remove(m, id); return 1; }
        if (z == WM_ZONE_TITLE) { m->drag = WM_DRAG_MOVE; m->drag_id = id; m->grab_dx = x - w->x; m->grab_dy = y - w->y; }
        else if (z == WM_ZONE_RESIZE) { m->drag = WM_DRAG_RESIZE; m->drag_id = id; m->start_w = w->w; m->start_h = w->h; m->start_px = x; m->start_py = y; }
    } else if (type == WM_EV_MOVE) {
        if (m->drag == WM_DRAG_MOVE) wm_move_to(m, m->drag_id, x - m->grab_dx, y - m->grab_dy);
        else if (m->drag == WM_DRAG_RESIZE) wm_resize_to(m, m->drag_id, m->start_w + (x - m->start_px), m->start_h + (y - m->start_py));
    } else m->drag = WM_DRAG_NONE;
    return m->redraws != before;
}

int wm_focus_next(wm_t *m) { if (m->count < 2) return 0; int bottom = m->win[m->order[0]].id; return wm_raise(m, bottom); }

int wm_tile(wm_t *m) {
    if (!m->count) return 0;
    int gap = 12, avail_w = m->sw - gap * (m->count + 1), cw = avail_w / m->count, ch = m->sh - m->top - m->bottom - 2 * gap;
    if (cw < WM_MIN_W) cw = WM_MIN_W; if (ch < WM_MIN_H) ch = WM_MIN_H;
    for (int p = 0; p < m->count; ++p) { wm_window *w = &m->win[m->order[p]]; w->w = cw; w->h = ch; w->x = gap + p * (cw + gap); w->y = m->top + gap; clamp_position(m, w); }
    ++m->redraws;
    return 1;
}
