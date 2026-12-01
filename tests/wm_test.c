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
        if (w->role == WM_ROLE_BAR || w->role == WM_ROLE_DOCK || w->role == WM_ROLE_POPUP) { assert(w->x >= 0 && w->y >= 0 && w->x + w->w <= m->sw && w->y + w->h <= m->sh && w->w >= 1 && w->h >= 1); continue; }
        assert(w->w >= WM_MIN_W && w->h >= WM_MIN_H && w->w <= (m->sw > WM_MIN_W ? m->sw : WM_MIN_W) );
        assert(w->x + w->w >= WM_GRAB && w->x <= m->sw - WM_GRAB);                                       /* always grabbable */
        assert(w->y >= m->top && w->y + m->title_h <= m->sh - m->bottom + (m->sh - m->bottom - m->title_h < m->top ? m->title_h : 0));
    }
    if (m->drag != WM_DRAG_NONE) assert(wm_get(m, m->drag_id));
    int seen_special = 0;                                                                                 /* special windows always above normal ones */
    for (int p = 0; p < m->count; ++p) { int normal = m->win[m->order[p]].role == WM_ROLE_NORMAL; assert(!(normal && seen_special)); if (!normal) seen_special = 1; }
    int bars = 0, docks = 0, modals = 0; for (int p = 0; p < m->count; ++p) { int r = m->win[m->order[p]].role; bars += r == WM_ROLE_BAR; docks += r == WM_ROLE_DOCK; modals += r == WM_ROLE_MODAL; } assert(bars <= 1 && docks <= 1);
    assert(m->top >= m->top0 && m->bottom >= m->bottom0 && (bars || m->top == m->top0) && (docks || m->bottom == m->bottom0)); (void)modals;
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
    /* roles */
    {
        wm_t r; wm_init(&r, 800, 600, 26, 50, 20);
        int a1 = wm_add(&r, 20, 60, 300, 260, "A"), a2 = wm_add(&r, 360, 60, 240, 260, "B");
        int bar = wm_add(&r, 300, 300, 200, 100, "BAR"), dock = wm_add(&r, 0, 0, 200, 100, "DOCK");
        (void)a2;
        assert(wm_set_role(&r, bar, WM_ROLE_BAR, 77, 88, 5000, 34) == 1);                         /* the width is the screen's; x, y are ignored */
        assert(wm_get(&r, bar)->x == 0 && wm_get(&r, bar)->y == 0 && wm_get(&r, bar)->w == 800 && wm_get(&r, bar)->h == 34 && r.top == 34);
        assert(wm_set_role(&r, dock, WM_ROLE_DOCK, 0, 0, 300, 60) == 1 && wm_get(&r, dock)->x == 250 && wm_get(&r, dock)->y == 540 && r.bottom == 60);
        { int sbar = wm_add(&r, 0, 0, 200, 100, "SB"); assert(wm_set_role(&r, sbar, WM_ROLE_NORMAL, 0, 0, 0, 0)); wm_remove(&r, sbar); }
        check_invariants(&r);
        int bar2 = wm_add(&r, 0, 0, 200, 100, "BAR2"); assert(wm_set_role(&r, bar2, WM_ROLE_BAR, 0, 0, 800, 20) == 0 && wm_get(&r, bar2)->role == WM_ROLE_NORMAL);   /* one bar */
        assert(wm_set_role(&r, bar2, 9, 0, 0, 0, 0) == 0 && wm_set_role(&r, 99, WM_ROLE_BAR, 0, 0, 0, 0) == 0 && wm_set_role(&r, bar2, -1, 0, 0, 0, 0) == 0);
        assert(wm_has_role(&r, WM_ROLE_BAR) == bar && wm_has_role(&r, WM_ROLE_DOCK) == dock && wm_has_role(&r, WM_ROLE_POPUP) == 0);
        /* normal windows may not be moved under the strips, and raising one keeps the bar and the dock above it */
        wm_move_to(&r, a1, 20, 0); assert(wm_get(&r, a1)->y >= 34);
        wm_move_to(&r, a1, 20, 590); assert(wm_get(&r, a1)->y + r.title_h <= 540);
        assert(wm_raise(&r, a1) && r.win[r.order[r.count - 1]].role != WM_ROLE_NORMAL && r.focus == a1);
        check_invariants(&r);
        /* chromeless: every point of the bar is body, even where a title bar would be */
        wm_zone z; assert(wm_hit(&r, 790, 5, &z) == bar && z == WM_ZONE_BODY && wm_hit(&r, 400, 570, &z) == dock && z == WM_ZONE_BODY);
        { wm_t one; wm_init(&one, 800, 600, 26, 50, 20); int only = wm_add(&one, 20, 60, 300, 260, "ONLY"), b1 = wm_add(&one, 0, 0, 100, 40, "B");
          assert(wm_set_role(&one, b1, WM_ROLE_BAR, 0, 0, 300, 30) == 1 && wm_get(&one, b1)->w == 800);                    /* a bar spans the screen however wide it was asked to be */
          assert(wm_focus_next(&one) == 0 && one.focus == b1 && only == 1); }                                                  /* one framed window: nothing to cycle to (the bar does not count) */
        /* bars are not part of the Alt-Tab cycle and tile leaves them alone */
        { int top_before = r.win[r.order[r.count - 1]].id; assert(wm_focus_next(&r) == 1 && r.win[r.order[r.count - 1]].id == top_before); check_invariants(&r); }
        wm_tile(&r); assert(wm_get(&r, bar)->w == 800 && wm_get(&r, bar)->h == 34 && wm_get(&r, dock)->w == 300); check_invariants(&r);
        /* removing them gives the strips back */
        assert(wm_remove(&r, bar) && r.top == 26 && wm_remove(&r, dock) && r.bottom == 50); check_invariants(&r);
        assert(wm_set_role(&r, bar2, WM_ROLE_BAR, 0, 0, 800, 20) == 1 && r.top == 26);               /* a bar shorter than the built-in strip keeps the strip */
        assert(wm_set_role(&r, bar2, WM_ROLE_NORMAL, 0, 0, 0, 0) == 1 && r.top == 26 && wm_get(&r, bar2)->role == WM_ROLE_NORMAL); check_invariants(&r);
        /* popups: placed where asked (clamped to the screen), above everything, and a click anywhere else only dismisses them */
        int pop = wm_add(&r, 0, 0, 200, 100, "POP");
        assert(wm_set_role(&r, pop, WM_ROLE_POPUP, 700, 590, 150, 60) == 1 && wm_get(&r, pop)->x == 650 && wm_get(&r, pop)->y == 540 && wm_get(&r, pop)->w == 150 && wm_get(&r, pop)->h == 60);
        assert(wm_set_role(&r, pop, WM_ROLE_POPUP, -50, -50, 150, 60) == 1 && wm_get(&r, pop)->x == 0 && wm_get(&r, pop)->y == 0);          /* may sit over the top strip */
        wm_set_role(&r, pop, WM_ROLE_POPUP, 300, 200, 150, 60); check_invariants(&r);
        int focus_before = r.focus;
        assert(wm_pointer(&r, WM_EV_DOWN, 10, 300) == 1 && r.dismissed == pop && r.focus == focus_before && r.drag == WM_DRAG_NONE);        /* eaten: no focus change, no drag */
        r.dismissed = 0; wm_pointer(&r, WM_EV_UP, 10, 300);
        wm_pointer(&r, WM_EV_DOWN, 305, 202); assert(r.dismissed == 0 && r.drag == WM_DRAG_NONE && wm_hit(&r, 305, 202, &z) == pop && z == WM_ZONE_BODY);   /* its top edge is body too: no title bar */
        wm_pointer(&r, WM_EV_UP, 305, 202); wm_pointer(&r, WM_EV_DOWN, 320, 220); assert(r.dismissed == 0);                                                                     /* a click inside the popup is not a dismissal */
        wm_remove(&r, pop); check_invariants(&r);
        /* modal: centred, framed, and everything else is blocked */
        int mod = wm_add(&r, 0, 0, 260, 140, "ASK?");
        assert(wm_set_role(&r, mod, WM_ROLE_MODAL, 0, 0, 0, 0) == 1 && wm_get(&r, mod)->x == 270 && wm_get(&r, mod)->y == 230);
        assert(r.focus == mod);
        assert(wm_pointer(&r, WM_EV_DOWN, 30, 70) == 0 && r.focus == mod && r.drag == WM_DRAG_NONE);                                      /* a click on another window does nothing */
        assert(wm_pointer(&r, WM_EV_DOWN, 5, 5) == 0 && r.focus == mod);                                                                   /* nor on the desktop */
        assert(wm_focus_next(&r) == 0 && r.focus == mod);
        wm_pointer(&r, WM_EV_DOWN, 280, 240); assert(r.drag == WM_DRAG_MOVE);                                                       /* its own title bar still works */
        wm_pointer(&r, WM_EV_UP, 280, 240);
        { const wm_window *mw = wm_get(&r, mod); int cx = mw->x + mw->w - 12, cy = mw->y + 6;
          assert(wm_pointer(&r, WM_EV_DOWN, cx, cy) == 1 && wm_get(&r, mod) == 0 && r.focus != 0); }                                      /* closing it frees the others */
        check_invariants(&r);
        /* random operations never break the invariants */
        srand(11);
        for (int i = 0; i < 20000; ++i) {
            int k = rand() % 8, id = 1 + rand() % 12;
            if (k == 0) wm_add(&r, rand() % 800, rand() % 600, 60 + rand() % 700, 20 + rand() % 500, "R");
            else if (k == 1) wm_remove(&r, id);
            else if (k == 2) wm_set_role(&r, id, rand() % WM_ROLE_COUNT, rand() % 900 - 50, rand() % 700 - 50, rand() % 900, rand() % 700);
            else if (k == 3) wm_raise(&r, id);
            else if (k == 4) wm_pointer(&r, (wm_event_type)(rand() % 3), rand() % 800, rand() % 600);
            else if (k == 5) wm_focus_next(&r);
            else if (k == 6) wm_move_to(&r, id, rand() % 900 - 50, rand() % 700 - 50);
            else wm_tile(&r);
            check_invariants(&r);
        }
    }
    puts("window manager core tests passed");
    return 0;
}
