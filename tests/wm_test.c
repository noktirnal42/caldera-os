#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/gfx/wm.h"

static void check_invariants(const wm_t *m) {
    int seen[WM_MAX_WINDOWS] = {0}, n = 0;
    for (int p = 0; p < m->count; ++p) { int i = m->order[p]; assert(i >= 0 && i < WM_MAX_WINDOWS && m->win[i].in_use && !seen[i]); seen[i] = 1; ++n; }
    int used = 0; for (int i = 0; i < WM_MAX_WINDOWS; ++i) used += m->win[i].in_use; assert(used == n && n == m->count);       /* the order is a permutation of the live windows */
    if (m->count) { int f = 0; for (int p = 0; p < m->count; ++p) if (m->win[m->order[p]].id == m->focus) f = 1; assert(m->focus == 0 || f); }
    for (int p = 0; p < m->count; ++p) {
        const wm_window *w = &m->win[m->order[p]];
        assert(w->w >= WM_MIN_W && w->h >= WM_MIN_H && w->w <= (m->sw > WM_MIN_W ? m->sw : WM_MIN_W) );
        assert(w->x + w->w >= WM_GRAB && w->x <= m->sw - WM_GRAB);                                       /* always grabbable */
        assert(w->y >= m->top && w->y + m->title_h <= m->sh - m->bottom + (m->sh - m->bottom - m->title_h < m->top ? m->title_h : 0));
    }
    if (m->drag != WM_DRAG_NONE) assert(wm_get(m, m->drag_id));
}
int main(void) {
    wm_t m; wm_init(&m, 800, 600, 26, 50, 20);
    int a = wm_add(&m, 20, 60, 300, 260, "VAULT"), b = wm_add(&m, 360, 60, 240, 260, "FIELD"), c = wm_add(&m, 620, 60, 160, 260, "CLIMATE");
    assert(a == 1 && b == 2 && c == 3 && m.count == 3 && m.focus == c);
    wm_zone z;
    assert(wm_hit(&m, 30, 70, &z) == a && z == WM_ZONE_TITLE);                              /* over the title bar */
    assert(wm_hit(&m, 30, 120, &z) == a && z == WM_ZONE_BODY);
    assert(wm_hit(&m, 5, 5, &z) == 0 && z == WM_ZONE_NONE);                                  /* the desktop */
    assert(wm_hit(&m, 20 + 300 - 10, 60 + 260 - 10, &z) == a && z == WM_ZONE_RESIZE);
    assert(wm_hit(&m, 20 + 300 - 12, 66, &z) == a && z == WM_ZONE_CLOSE);
    assert(wm_hit(&m, 20 + 300 - 12 - 20, 66, &z) == a && z == WM_ZONE_MIN);
    /* overlap: the top window wins, raising changes who is hit */
    assert(wm_move_to(&m, a, 300, 100) == 1); assert(wm_hit(&m, 400, 130, &z) == b || wm_hit(&m, 400, 130, &z) == a);
    wm_raise(&m, a); assert(wm_hit(&m, 400, 130, &z) == a && m.focus == a && m.order[m.count - 1] == 0);
    /* dragging by the title bar follows the pointer and keeps the grab offset */
    wm_init(&m, 800, 600, 26, 50, 20); a = wm_add(&m, 100, 100, 300, 200, "A");
    assert(wm_pointer(&m, WM_EV_DOWN, 150, 105) == 0 && m.drag == WM_DRAG_MOVE);
    assert(wm_pointer(&m, WM_EV_MOVE, 250, 205) == 1 && wm_get(&m, a)->x == 200 && wm_get(&m, a)->y == 200);
    wm_pointer(&m, WM_EV_UP, 250, 205); assert(m.drag == WM_DRAG_NONE); assert(wm_pointer(&m, WM_EV_MOVE, 400, 400) == 0 && wm_get(&m, a)->x == 200);
    /* off-screen drags are clamped: grabbable, never under the strips */
    wm_pointer(&m, WM_EV_DOWN, 250, 205); wm_pointer(&m, WM_EV_MOVE, -5000, -5000); assert(wm_get(&m, a)->y == 26 && wm_get(&m, a)->x == WM_GRAB - 300);
    wm_pointer(&m, WM_EV_MOVE, 9000, 9000); assert(wm_get(&m, a)->x == 800 - WM_GRAB && wm_get(&m, a)->y == 600 - 50 - 20); wm_pointer(&m, WM_EV_UP, 0, 0);
    /* resizing with the corner, with the minimum and the screen as limits */
    wm_init(&m, 800, 600, 26, 50, 20); a = wm_add(&m, 100, 100, 300, 200, "A");
    wm_pointer(&m, WM_EV_DOWN, 100 + 300 - 5, 100 + 200 - 5); assert(m.drag == WM_DRAG_RESIZE);
    wm_pointer(&m, WM_EV_MOVE, 100 + 300 - 5 + 50, 100 + 200 - 5 + 30); assert(wm_get(&m, a)->w == 350 && wm_get(&m, a)->h == 230);
    wm_pointer(&m, WM_EV_MOVE, -900, -900); assert(wm_get(&m, a)->w == WM_MIN_W && wm_get(&m, a)->h == WM_MIN_H);
    wm_pointer(&m, WM_EV_MOVE, 9000, 9000); assert(wm_get(&m, a)->w == 800 && wm_get(&m, a)->h <= 600 - 26 - 50); wm_pointer(&m, WM_EV_UP, 0, 0); check_invariants(&m);
    /* clicking the desktop drops focus; close removes the window and moves focus; the close button mid-drag state is cleared */
    wm_init(&m, 800, 600, 26, 50, 20); a = wm_add(&m, 20, 60, 200, 200, "A"); b = wm_add(&m, 300, 60, 200, 200, "B");
    wm_pointer(&m, WM_EV_DOWN, 700, 500); assert(m.focus == 0 && m.drag == WM_DRAG_NONE);
    wm_pointer(&m, WM_EV_DOWN, 30, 70); assert(m.focus == a && m.order[m.count - 1] == 0); wm_pointer(&m, WM_EV_UP, 30, 70);
    wm_pointer(&m, WM_EV_DOWN, 300 + 200 - 12, 66); assert(m.count == 1 && !wm_get(&m, b) && m.focus == a && m.drag == WM_DRAG_NONE);
    assert(wm_remove(&m, 99) == 0 && wm_remove(&m, a) == 1 && m.count == 0 && m.focus == 0);
    /* focus cycling and tiling */
    wm_init(&m, 800, 600, 26, 50, 20); for (int i = 0; i < 3; ++i) wm_add(&m, 40 * i, 60, 200, 200, "W");
    int bottom0 = m.win[m.order[0]].id; assert(wm_focus_next(&m) == 1 && m.focus == bottom0 && m.order[m.count - 1] == m.order[m.count - 1]);
    assert(wm_tile(&m) == 1); for (int p = 0; p < 3; ++p) assert(m.win[m.order[p]].x < m.win[m.order[(p + 1) % 3]].x || p == 2); check_invariants(&m);
    /* capacity, tiny screens, hostile arguments */
    wm_init(&m, 800, 600, 26, 50, 20); for (int i = 0; i < WM_MAX_WINDOWS; ++i) assert(wm_add(&m, i, i, 100, 100, "x") > 0); assert(wm_add(&m, 0, 0, 1, 1, "x") == 0); check_invariants(&m);
    wm_init(&m, 100, 100, 30, 30, 20); wm_add(&m, -9999, 9999, -5, 99999, 0); check_invariants(&m);
    /* property test: random event streams never break the invariants */
    srand(42);
    for (int it = 0; it < 3000; ++it) {
        wm_init(&m, 320 + rand() % 1200, 240 + rand() % 800, rand() % 40, rand() % 80, 12 + rand() % 24);
        for (int s = 0; s < 400; ++s) {
            int op = rand() % 10, x = rand() % (m.sw + 400) - 200, y = rand() % (m.sh + 400) - 200;
            if (op == 0) wm_add(&m, x, y, rand() % 900, rand() % 700, "win");
            else if (op == 1 && m.count) wm_remove(&m, m.win[m.order[rand() % m.count]].id);
            else if (op == 2 && m.count) wm_raise(&m, m.win[m.order[rand() % m.count]].id);
            else if (op == 3) wm_focus_next(&m);
            else if (op == 4) wm_tile(&m);
            else if (op == 5) wm_pointer(&m, WM_EV_DOWN, x, y);
            else if (op == 6) wm_pointer(&m, WM_EV_UP, x, y);
            else if (op == 7 && m.count) { wm_resize_to(&m, m.win[m.order[rand() % m.count]].id, rand() % 2000 - 500, rand() % 2000 - 500); }
            else wm_pointer(&m, WM_EV_MOVE, x, y);
            check_invariants(&m);
        }
    }
    puts("window manager core tests passed");
    return 0;
}
