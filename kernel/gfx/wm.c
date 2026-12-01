#include "wm.h"

static void zero(void *p, unsigned n) { unsigned char *b = p; while (n--) *b++ = 0; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int index_of(const wm_t *m, int id) { if (id <= 0) return -1; for (int i = 0; i < WM_MAX_WINDOWS; ++i) if (m->win[i].in_use && m->win[i].id == id) return i; return -1; }
static int order_pos(const wm_t *m, int idx) { for (int p = 0; p < m->count; ++p) if (m->order[p] == idx) return p; return -1; }

void wm_init(wm_t *m, int sw, int sh, int top, int bottom, int title_h) {
    zero(m, sizeof *m);
    m->sw = sw; m->sh = sh; m->top = top; m->bottom = bottom; m->top0 = top; m->bottom0 = bottom; m->title_h = title_h; m->border = 1; m->next_id = 1;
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
    m->order[m->count++] = idx;
    wm_raise(m, n->id);                                                      /* on top of the framed windows (below any bar, dock or dialog) and focused */
    ++m->redraws;
    return n->id;
}

int wm_raise(wm_t *m, int id) {
    int idx = index_of(m, id); if (idx < 0) return 0;
    int p = order_pos(m, idx);
    for (int i = p; i + 1 < m->count; ++i) m->order[i] = m->order[i + 1];
    m->order[m->count - 1] = idx;
    int final = m->count - 1;
    if (m->win[idx].role == WM_ROLE_NORMAL) {                                  /* bar, dock, popups and dialogs stay above it */
        int below = m->count - 1; while (below > 0 && m->win[m->order[below - 1]].role != WM_ROLE_NORMAL) --below;      /* just under the topmost run of special windows */
        for (int i = m->count - 1; i > below; --i) m->order[i] = m->order[i - 1];
        m->order[below] = idx; final = below;
    }
    if (m->focus != id || p != final) ++m->redraws;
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
    int role = m->win[idx].role; m->win[idx].role = WM_ROLE_NORMAL;
    if (role == WM_ROLE_BAR) m->top = m->top0; else if (role == WM_ROLE_DOCK) m->bottom = m->bottom0;
    ++m->redraws;
    return 1;
}
int wm_has_role(const wm_t *m, int role) { for (int p = 0; p < m->count; ++p) if (m->win[m->order[p]].role == role) return m->win[m->order[p]].id; return 0; }
int wm_set_role(wm_t *m, int id, int role, int x, int y, int rw, int rh) {
    int idx = index_of(m, id); if (idx < 0 || role < 0 || role >= WM_ROLE_COUNT) return 0;
    wm_window *w = &m->win[idx]; int old = w->role;
    if ((role == WM_ROLE_BAR || role == WM_ROLE_DOCK) && old != role && wm_has_role(m, role)) return 0;
    if (old == WM_ROLE_BAR) m->top = m->top0; else if (old == WM_ROLE_DOCK) m->bottom = m->bottom0;
    w->role = role;
    if (role == WM_ROLE_BAR || role == WM_ROLE_DOCK || role == WM_ROLE_POPUP) { if (rw > 0) w->w = clampi(rw, 1, m->sw); if (rh > 0) w->h = clampi(rh, 1, m->sh); }
    if (role == WM_ROLE_BAR) { w->x = 0; w->y = 0; w->w = m->sw; if (w->h > m->sh / 3) w->h = m->sh / 3; m->top = w->h > m->top0 ? w->h : m->top0; }
    else if (role == WM_ROLE_DOCK) { if (w->w > m->sw) w->w = m->sw; if (w->h > m->sh / 3) w->h = m->sh / 3; w->x = (m->sw - w->w) / 2; w->y = m->sh - w->h; m->bottom = w->h > m->bottom0 ? w->h : m->bottom0; }
    else if (role == WM_ROLE_POPUP) { w->x = clampi(x, 0, m->sw > w->w ? m->sw - w->w : 0); w->y = clampi(y, 0, m->sh > w->h ? m->sh - w->h : 0); }
    else if (role == WM_ROLE_MODAL) { w->w = clampi(w->w, WM_MIN_W, m->sw > WM_MIN_W ? m->sw : WM_MIN_W); w->h = clampi(w->h, WM_MIN_H, m->sh > WM_MIN_H ? m->sh : WM_MIN_H); w->x = (m->sw - w->w) / 2; w->y = (m->sh - w->h) / 2; clamp_position(m, w); }
    else { w->w = clampi(w->w, WM_MIN_W, m->sw > WM_MIN_W ? m->sw : WM_MIN_W); w->h = clampi(w->h, WM_MIN_H, m->sh > WM_MIN_H ? m->sh : WM_MIN_H); clamp_position(m, w); }
    for (int p = 0; p < m->count; ++p) { wm_window *o = &m->win[m->order[p]]; if (o->role == WM_ROLE_NORMAL || o->role == WM_ROLE_MODAL) clamp_position(m, o); }   /* the strips may have grown */
    wm_raise(m, id); ++m->redraws;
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
        if (w->role == WM_ROLE_BAR || w->role == WM_ROLE_DOCK || w->role == WM_ROLE_POPUP) { if (zone) *zone = WM_ZONE_BODY; return w->id; }   /* no frame: all body */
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
        int pop = wm_has_role(m, WM_ROLE_POPUP);
        if (pop && id != pop) { m->dismissed = pop; ++m->redraws; return 1; }                  /* a click outside a popup only dismisses it */
        int modal = wm_has_role(m, WM_ROLE_MODAL);
        if (modal && id != modal) return 0;                                                     /* everything else is blocked while a dialog is up */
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

int wm_focus_next(wm_t *m) {
    if (m->count < 2 || wm_has_role(m, WM_ROLE_MODAL)) return 0;
    int n = 0, first = -1;
    for (int p = 0; p < m->count; ++p) if (m->win[m->order[p]].role == WM_ROLE_NORMAL) { if (first < 0) first = p; ++n; }
    return n < 2 ? 0 : wm_raise(m, m->win[m->order[first]].id);                  /* the bottom framed window comes to the top; bars, popups and dialogs are not part of the cycle */
}

int wm_tile(wm_t *m) {
    int n = 0; for (int p = 0; p < m->count; ++p) n += m->win[m->order[p]].role == WM_ROLE_NORMAL;
    if (!n) return 0;
    int gap = 12, avail_w = m->sw - gap * (n + 1), cw = avail_w / n, ch = m->sh - m->top - m->bottom - 2 * gap;
    if (cw < WM_MIN_W) cw = WM_MIN_W; if (ch < WM_MIN_H) ch = WM_MIN_H;
    int k = 0;
    for (int p = 0; p < m->count; ++p) { wm_window *w = &m->win[m->order[p]]; if (w->role != WM_ROLE_NORMAL) continue; w->w = cw; w->h = ch; w->x = gap + k * (cw + gap); w->y = m->top + gap; clamp_position(m, w); ++k; }
    ++m->redraws;
    return 1;
}
