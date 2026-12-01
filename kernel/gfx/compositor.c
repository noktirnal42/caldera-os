#include "compositor.h"

static void copy_str(char *dst, unsigned cap, const char *src) { unsigned i = 0; for (; src && src[i] && i + 1 < cap; ++i) dst[i] = src[i]; dst[i] = 0; }
static void note(caldera_comp *c, const char *a, const char *b, int n1, int n2, int numbers) {
    unsigned i = 0; char *d = c->note; const unsigned cap = COMP_NOTE_MAX;
    for (const char *s = a; s && *s && i + 1 < cap; ++s) d[i++] = *s;
    for (const char *s = b; s && *s && i + 1 < cap; ++s) d[i++] = *s;
    if (numbers) {
        for (int k = 0; k < 2; ++k) {
            int v = k ? n2 : n1; char t[12]; int len = 0; unsigned u = v < 0 ? (unsigned)(-v) : (unsigned)v;
            if (i + 1 < cap) d[i++] = k ? ',' : ' ';
            if (v < 0 && i + 1 < cap) d[i++] = '-';
            do { t[len++] = (char)('0' + u % 10); u /= 10; } while (u);
            while (len && i + 1 < cap) d[i++] = t[--len];
        }
    }
    d[i] = 0;
}

void caldera_comp_init(caldera_comp *c, int w, int h) {
    unsigned char *z = (unsigned char *)c; for (unsigned i = 0; i < sizeof *c; ++i) z[i] = 0;
    c->w = w; c->h = h; c->px = w / 2; c->py = h / 2;
    caldera_desktop_layout(&c->wm, w, h);
}
void caldera_comp_set_status(caldera_comp *c, const char *s) { copy_str(c->status, sizeof c->status, s); }
void caldera_comp_set_winsrv(caldera_comp *c, winsrv *s) { c->srv = s; c->ncl = 0; c->capture = 0; }
static void track_focus(caldera_comp *c);
static uint32_t client_of(const caldera_comp *c, int wm_id) { for (int i = 0; i < c->ncl; ++i) if (c->cl[i].wm_id == wm_id) return c->cl[i].cid; return 0; }
int caldera_comp_sync_clients(caldera_comp *c) {
    if (!c->srv) return 0;
    int changed = 0;
    for (int i = 0; i < c->ncl;) {                                                                  /* windows that are gone on either side */
        win_client *w = winsrv_get(c->srv, c->cl[i].cid, WIN_ANY_OWNER); int in_wm = wm_get(&c->wm, c->cl[i].wm_id) != 0;
        if (w && in_wm) { ++i; continue; }
        if (w) winsrv_close(c->srv, c->cl[i].cid, WIN_ANY_OWNER);
        if (in_wm) wm_remove(&c->wm, c->cl[i].wm_id);
        if (c->capture == c->cl[i].cid) c->capture = 0;
        c->cl[i] = c->cl[--c->ncl]; changed = 1;
    }
    for (int i = 0; i < WIN_MAX; ++i) {                                                             /* new client windows */
        win_client *w = &c->srv->w[i]; if (!w->used) continue;
        int known = 0; for (int k = 0; k < c->ncl; ++k) known |= c->cl[k].cid == w->id; if (known || c->ncl >= WIN_MAX) continue;
        int n = c->ncl, id = wm_add(&c->wm, 90 + 28 * n, 90 + 24 * n, w->w + 2, w->h + c->wm.title_h + 2, w->title);
        if (id) { const wm_window *nw = wm_get(&c->wm, id); c->cl[c->ncl].wm_id = id; c->cl[c->ncl].cid = w->id; c->cl[c->ncl].nw = nw->w - 2; c->cl[c->ncl].nh = nw->h - c->wm.title_h - 2; c->cl[c->ncl].role = WM_ROLE_NORMAL; c->cl[c->ncl].close_pending = 0; c->cl[c->ncl].pw = w->w; c->cl[c->ncl].ph = w->h; ++c->ncl; changed = 1; }
    }
    if (c->wm.dismissed) { uint32_t cid = client_of(c, c->wm.dismissed); if (cid) { win_event e = { WIN_EV_CLOSE, 0, 0, 0, 0 }; winsrv_push_event(c->srv, cid, &e); } c->wm.dismissed = 0; }
    for (int i = 0; i < c->ncl; ++i) {                                                              /* a program asked for a role (bar, dock, popup, dialog), or a chromeless picture changed size */
        win_client *w = winsrv_get(c->srv, c->cl[i].cid, WIN_ANY_OWNER); const wm_window *ww = wm_get(&c->wm, c->cl[i].wm_id); if (!w || !ww) continue;
        int chromeless = w->role == WM_ROLE_BAR || w->role == WM_ROLE_DOCK || w->role == WM_ROLE_POPUP;
        if (w->role != c->cl[i].role || (chromeless && (ww->w != w->w || ww->h != w->h))) {
            if (!chromeless && c->cl[i].role != w->role && (c->cl[i].role == WM_ROLE_BAR || c->cl[i].role == WM_ROLE_DOCK || c->cl[i].role == WM_ROLE_POPUP)) wm_resize_to(&c->wm, c->cl[i].wm_id, w->w + 2, w->h + c->wm.title_h + 2);   /* back to a framed window: room for the frame */
            if (wm_set_role(&c->wm, c->cl[i].wm_id, w->role, w->role_x, w->role_y, w->w, w->h)) { c->cl[i].role = w->role; changed = 1; }
            else { w->role = c->cl[i].role; }                                                       /* refused (a second bar): the program keeps what it had */
            if (chromeless) { c->cl[i].nw = w->w; c->cl[i].nh = w->h; }
        }
    }
    for (int i = 0; i < c->ncl; ++i) {                                                              /* the program changed its own picture size (a viewer opening a bigger image): the framed window follows it */
        win_client *w = winsrv_get(c->srv, c->cl[i].cid, WIN_ANY_OWNER); const wm_window *ww = wm_get(&c->wm, c->cl[i].wm_id);
        if (!w || !ww || w->role == WM_ROLE_BAR || w->role == WM_ROLE_DOCK || w->role == WM_ROLE_POPUP) continue;
        if (w->w != c->cl[i].pw || w->h != c->cl[i].ph) {
            c->cl[i].pw = w->w; c->cl[i].ph = w->h;
            wm_resize_to(&c->wm, c->cl[i].wm_id, w->w + 2, w->h + c->wm.title_h + 2);
            ww = wm_get(&c->wm, c->cl[i].wm_id); c->cl[i].nw = ww->w - 2; c->cl[i].nh = ww->h - c->wm.title_h - 2;      /* what the program was last told: no RESIZE event for a change it made itself */
            changed = 1;
        }
    }
    for (int i = 0; i < c->ncl; ++i) {                                                              /* the user resized a window: tell its program (once the drag has ended) */
        const wm_window *w = wm_get(&c->wm, c->cl[i].wm_id); if (!w || c->wm.drag != WM_DRAG_NONE || c->cl[i].role == WM_ROLE_BAR || c->cl[i].role == WM_ROLE_DOCK || c->cl[i].role == WM_ROLE_POPUP) continue;
        int bw = w->w - 2, bh = w->h - c->wm.title_h - 2;
        if (bw != c->cl[i].nw || bh != c->cl[i].nh) { win_event e = { WIN_EV_RESIZE, bw, bh, 0, 0 }; winsrv_push_event(c->srv, c->cl[i].cid, &e); c->cl[i].nw = bw; c->cl[i].nh = bh; }
    }
    track_focus(c);                                                                                   /* a window that appeared with the focus (or took it when another went away) says so */
    return changed;
}
static void push_rel(caldera_comp *c, uint32_t cid, int kind, int x, int y, int bk, int mods) {
    int wm_id = 0; for (int i = 0; i < c->ncl; ++i) if (c->cl[i].cid == cid) wm_id = c->cl[i].wm_id;
    const wm_window *w = wm_get(&c->wm, wm_id); if (!w) return;
    int bare = w->role == WM_ROLE_BAR || w->role == WM_ROLE_DOCK || w->role == WM_ROLE_POPUP;      /* no frame: the picture starts at the window's corner */
    win_event e = { (uint32_t)kind, x - (w->x + (bare ? 0 : 1)), y - (w->y + (bare ? 0 : c->wm.title_h + 1)), bk, (uint32_t)mods }; winsrv_push_event(c->srv, cid, &e);
}
static int draw_client(void *ctx, int wm_id, const caldera_surface *s, int bx, int by, int bw, int bh) {
    caldera_comp *c = ctx; uint32_t cid = client_of(c, wm_id); win_client *w = cid ? winsrv_get(c->srv, cid, WIN_ANY_OWNER) : 0; if (!w) return 0;
    for (int y = 0; y < bh && y < w->h; ++y) {
        int sy = by + y; if (sy < 0 || sy >= (int)s->height) continue;
        int x0 = bx < 0 ? -bx : 0, x1 = bw < w->w ? bw : w->w; if (bx + x1 > (int)s->width) x1 = (int)s->width - bx;
        volatile uint32_t *row = s->px + (uint64_t)sy * s->stride + bx; const uint32_t *src = w->px + y * w->w;
        for (int x = x0; x < x1; ++x) { uint32_t v = src[x] & 0xFFFFFFu; row[x] = s->bgr ? ((v & 0xFF) << 16 | (v & 0xFF00) | (v >> 16)) : v; }              /* a straight copy of the client's pixels (0xRRGGBB) in the surface's pixel order */
    }
    return 1;
}

static const wm_window *window_by_title(const caldera_comp *c, const char *title) {
    for (int p = 0; p < c->wm.count; ++p) { const wm_window *w = &c->wm.win[c->wm.order[p]]; if (w->title[0] == title[0]) return w; }
    return 0;
}
static const char *focused_title(const caldera_comp *c) { const wm_window *w = wm_get(&c->wm, c->wm.focus); return w ? w->title : ""; }

/* Open the window of that name (a closed one is created in its home place) or bring it to the front. */
static void open_or_raise(caldera_comp *c, const char *title) {
    const wm_window *w = window_by_title(c, title);
    if (w) { wm_raise(&c->wm, w->id); note(c, "focus ", title, 0, 0, 0); return; }
    int x, y, ww, hh; caldera_desktop_default_rect(c->w, c->h, title, &x, &y, &ww, &hh);
    if (wm_add(&c->wm, x, y, ww, hh, title)) note(c, "opened ", title, 0, 0, 0); else note(c, "no room to open ", title, 0, 0, 0);
}

static void commit_line(caldera_comp *c) {
    int start = c->text_len; while (start > 0 && c->text[start - 1] != '\n') --start;
    copy_str(c->last_line, sizeof c->last_line, c->text + start);
    ++c->lines;
}
static void type_char(caldera_comp *c, int key) {
    if (c->text_len > COMP_TEXT_MAX - 8) {                                            /* full: scroll, dropping the oldest line (or half the buffer if it is one long line) */
        int cut = 0; while (cut < c->text_len && c->text[cut] != '\n') ++cut; cut = cut < c->text_len ? cut + 1 : c->text_len / 2;
        for (int i = cut; i < c->text_len; ++i) c->text[i - cut] = c->text[i];
        c->text_len -= cut;
    }
    c->text[c->text_len++] = (char)key; c->text[c->text_len] = 0;
}

static void track_focus(caldera_comp *c) {
    uint32_t now = c->srv ? client_of(c, c->wm.focus) : 0;
    if (now == c->focus_cid) return;
    if (c->focus_cid && winsrv_get(c->srv, c->focus_cid, WIN_ANY_OWNER)) { win_event o = { WIN_EV_FOCUS, 0, 0, 0, 0 }; winsrv_push_event(c->srv, c->focus_cid, &o); }
    if (now) { win_event i = { WIN_EV_FOCUS, 0, 0, 1, 0 }; winsrv_push_event(c->srv, now, &i); }
    c->focus_cid = now;
}
static int client_index(const caldera_comp *c, int wm_id) { for (int i = 0; i < c->ncl; ++i) if (c->cl[i].wm_id == wm_id) return i; return -1; }
static unsigned handle_inner(caldera_comp *c, const input_event *e);
/* Tells programs when they gain or lose the focus, whatever caused the change (a click, Alt-Tab, a closed window). */
unsigned caldera_comp_handle(caldera_comp *c, const input_event *e) { unsigned out = handle_inner(c, e); track_focus(c); return out; }
static unsigned handle_inner(caldera_comp *c, const input_event *e) {
    unsigned out = 0; ++c->events;
    if (c->srv && e->kind == INPUT_EV_SCROLL) {                                                  /* the wheel goes to the window under the pointer, framed or not */
        wm_zone z; int hit = wm_hit(&c->wm, e->x, e->y, &z); uint32_t cid = hit ? client_of(c, hit) : 0;
        if (cid && (z == WM_ZONE_BODY || z == WM_ZONE_RESIZE)) push_rel(c, cid, WIN_EV_SCROLL, e->x, e->y, e->dz, e->mods);
        return 0;
    }
    if (c->srv && e->kind == INPUT_EV_POINTER_DOWN && e->button == 0 && c->capture == 0) {        /* a dialog is up: nothing else may be clicked */
        int modal = wm_has_role(&c->wm, WM_ROLE_MODAL);
        if (modal) { wm_zone z; int hit = wm_hit(&c->wm, e->x, e->y, &z); if (hit != modal) { c->px = e->x; c->py = e->y; return COMP_CURSOR; } }
        wm_zone z; int hit = wm_hit(&c->wm, e->x, e->y, &z); int ci = hit ? client_index(c, hit) : -1;
        int pop = wm_has_role(&c->wm, WM_ROLE_POPUP);
        if (pop && hit != pop) { c->px = e->x; c->py = e->y; c->wm.dismissed = pop; return COMP_SCENE | COMP_CURSOR; }          /* a click elsewhere only dismisses a popup */
        if (ci >= 0 && z == WM_ZONE_CLOSE) {                                                     /* the close box of a program's window: ask the program first */
            c->px = e->x; c->py = e->y;
            if (c->cl[ci].close_pending) { c->cl[ci].close_pending = 0; /* second click: force it (falls through to the window manager) */ }
            else { c->cl[ci].close_pending = 1; win_event q = { WIN_EV_CLOSE, 0, 0, 0, 0 }; winsrv_push_event(c->srv, c->cl[ci].cid, &q); note(c, "close requested ", wm_get(&c->wm, hit)->title, 0, 0, 0); return COMP_CURSOR | COMP_NOTE; }
        }
    }
    if (c->srv && (e->kind == INPUT_EV_POINTER_MOVE || e->kind == INPUT_EV_POINTER_UP) && c->capture) {          /* a drag that started in a client window belongs to it */
        c->px = e->x; c->py = e->y; push_rel(c, c->capture, e->kind == INPUT_EV_POINTER_MOVE ? WIN_EV_POINTER_MOVE : WIN_EV_POINTER_UP, e->x, e->y, e->button, e->mods);
        if (e->kind == INPUT_EV_POINTER_UP) c->capture = 0;
        return COMP_CURSOR;
    }
    if (c->srv && e->kind == INPUT_EV_POINTER_DOWN && e->button == 0 && (wm_has_role(&c->wm, WM_ROLE_DOCK) || caldera_desktop_dock_hit(c->w, c->h, e->x, e->y) < 0)) {
        wm_zone z; int hit = wm_hit(&c->wm, e->x, e->y, &z); uint32_t cid = hit ? client_of(c, hit) : 0;
        if (cid && z == WM_ZONE_BODY) {
            c->px = e->x; c->py = e->y; wm_raise(&c->wm, hit); c->capture = cid; ++c->clicks;
            push_rel(c, cid, WIN_EV_POINTER_DOWN, e->x, e->y, e->button, e->mods); note(c, "focus ", wm_get(&c->wm, hit)->title, 0, 0, 0);
            return COMP_SCENE | COMP_CURSOR | COMP_NOTE;
        }
    }
    if (e->kind == INPUT_EV_KEY && c->srv && !((e->mods & INPUT_MOD_ALT) && e->key == '\t')) {
        uint32_t cid = client_of(c, c->wm.focus);
        if (cid) { push_rel(c, cid, WIN_EV_KEY, c->px, c->py, e->key, e->mods); return 0; }
    }
    if (e->kind == INPUT_EV_POINTER_MOVE) {
        c->px = e->x; c->py = e->y; out |= COMP_CURSOR;
        if (c->wm.drag != WM_DRAG_NONE && wm_pointer(&c->wm, WM_EV_MOVE, e->x, e->y)) out |= COMP_SCENE;
    } else if (e->kind == INPUT_EV_POINTER_DOWN && e->button == 0) {
        c->px = e->x; c->py = e->y; ++c->clicks;
        int tile = wm_has_role(&c->wm, WM_ROLE_DOCK) ? -1 : caldera_desktop_dock_hit(c->w, c->h, e->x, e->y);
        if (tile >= 0) {
            if (tile == 0) open_or_raise(c, "VAULT"); else if (tile == 1) open_or_raise(c, "FIELD"); else if (tile == 6) open_or_raise(c, "CLIMATE"); else { note(c, "dock tile has no program yet", "", 0, 0, 0); return COMP_NOTE; }
            return COMP_SCENE | COMP_NOTE;
        }
        wm_zone z; int hit = wm_hit(&c->wm, e->x, e->y, &z);
        int before_focus = c->wm.focus, before_count = c->wm.count;
        char title[WM_TITLE_MAX]; copy_str(title, sizeof title, hit ? wm_get(&c->wm, hit)->title : "");
        if (wm_pointer(&c->wm, WM_EV_DOWN, e->x, e->y)) out |= COMP_SCENE;
        if (hit && c->wm.count < before_count) { note(c, "closed ", title, 0, 0, 0); out |= COMP_NOTE; }
        else if (c->wm.focus != before_focus) { note(c, "focus ", c->wm.focus ? focused_title(c) : "desktop", 0, 0, 0); out |= COMP_NOTE; }
    } else if (e->kind == INPUT_EV_POINTER_UP && e->button == 0) {
        c->px = e->x; c->py = e->y;
        wm_drag drag = c->wm.drag; int id = c->wm.drag_id;
        if (drag != WM_DRAG_NONE) {
            if (wm_pointer(&c->wm, WM_EV_UP, e->x, e->y)) out |= COMP_SCENE;
            const wm_window *w = wm_get(&c->wm, id);
            if (w) {
                if (drag == WM_DRAG_MOVE) { ++c->drags; note(c, "moved ", w->title, w->x, w->y, 1); } else { ++c->resizes; note(c, "resized ", w->title, w->w, w->h, 1); }
                out |= COMP_NOTE;
            }
        }
        out |= COMP_CURSOR;
    } else if (e->kind == INPUT_EV_KEY) {
        int key = e->key;
        if (key == '\t' && (e->mods & INPUT_MOD_ALT)) { if (wm_focus_next(&c->wm)) { note(c, "focus ", focused_title(c), 0, 0, 0); return COMP_SCENE | COMP_NOTE; } return 0; }
        if (e->mods & (INPUT_MOD_ALT | INPUT_MOD_CTRL | INPUT_MOD_META)) return 0;                  /* shortcuts are not text */
        const wm_window *f = wm_get(&c->wm, c->wm.focus);
        if (!f || f->title[0] != 'F') return 0;                                                    /* only FIELD takes text */
        if (key >= 32 && key < 127) { type_char(c, key); out |= COMP_SCENE; }
        else if (key == '\n') { commit_line(c); type_char(c, '\n'); out |= COMP_SCENE | COMP_LINE; }
        else if (key == 8) { if (c->text_len > 0) { c->text[--c->text_len] = 0; out |= COMP_SCENE; } }
    }
    return out;
}

void caldera_comp_render(const caldera_comp *c, const caldera_surface *s) {
    static const char *lines[] = { "Click a window to focus it.", "Drag a title bar to move it and", "the corner to resize it. Click", "a dock tile to open its window." };
    caldera_desktop_content content = { "Strata", lines, 4, c->status[0] ? c->status : "LIVE", c->text, c->srv ? draw_client : 0, (void *)c, wm_has_role(&c->wm, WM_ROLE_BAR) != 0, wm_has_role(&c->wm, WM_ROLE_DOCK) != 0 };
    caldera_desktop_windows(s, &c->wm, &content);
    caldera_desktop_chrome(s, &content);
}

/* A classic arrow, 12 x 19: 'X' dark outline, 'o' light fill. */
static const char *const arrow[COMP_CURSOR_H] = {
    "X           ", "XX          ", "XoX         ", "XooX        ", "XoooX       ", "XooooX      ", "XoooooX     ", "XooooooX    ", "XoooooooX   ", "XooooooooX  ",
    "XoooooooooX ", "XoooooXXXXXX", "XooXooX     ", "XoX XooX    ", "XX  XooX    ", "X    XooX   ", "     XooX   ", "      XooX  ", "      XXXX  " };
void caldera_comp_cursor_rect(const caldera_comp *c, int *x, int *y, int *w, int *h) {
    int x0 = c->px, y0 = c->py, x1 = x0 + COMP_CURSOR_W, y1 = y0 + COMP_CURSOR_H;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > c->w) x1 = c->w; if (y1 > c->h) y1 = c->h;
    *x = x0; *y = y0; *w = x1 > x0 ? x1 - x0 : 0; *h = y1 > y0 ? y1 - y0 : 0;
}
void caldera_comp_draw_cursor(const caldera_comp *c, const caldera_surface *s) {
    for (int r = 0; r < COMP_CURSOR_H; ++r)
        for (int k = 0; k < COMP_CURSOR_W; ++k) {
            char ch = arrow[r][k];
            if (ch == 'X') caldera_gfx_fill(s, c->px + k, c->py + r, 1, 1, CAL_OBSIDIAN);
            else if (ch == 'o') caldera_gfx_fill(s, c->px + k, c->py + r, 1, 1, CAL_FUMAROLE);
        }
}
