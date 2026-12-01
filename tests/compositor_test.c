#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/gfx/compositor.h"

#define W 1024
#define H 640
#define GUARD 4096
static uint32_t *region;                                   /* canaries before and after the pixels catch any write outside the surface */
static caldera_surface surf(void) { caldera_surface s = { region + GUARD, W, H, W, 0 }; return s; }
static void check_guards(void) { for (int i = 0; i < GUARD; ++i) assert(region[i] == 0xDEADBEEFu && region[GUARD + W * H + i] == 0xDEADBEEFu); }
static long cal_live; static void *cal_alloc(uint64_t b) { ++cal_live; return calloc(1, (size_t)b); } static void cal_free(void *p, uint64_t b) { (void)b; --cal_live; free(p); }
static caldera_comp c;
static input_event ev(int kind, int x, int y, int button, int key, int mods) { input_event e = { kind, x, y, button, 0, key, mods }; return e; }
static unsigned send(int kind, int x, int y, int button) { input_event e = ev(kind, x, y, button, 0, 0); return caldera_comp_handle(&c, &e); }
static unsigned key(int k, int mods) { input_event e = ev(INPUT_EV_KEY, c.px, c.py, 0, k, mods); return caldera_comp_handle(&c, &e); }
static const wm_window *find(const char *title) { for (int i = 0; i < WM_MAX_WINDOWS; ++i) if (c.wm.win[i].in_use && c.wm.win[i].title[0] == title[0]) return &c.wm.win[i]; return 0; }
static int title_point(const wm_window *w, int *x, int *y) { *x = w->x + 40; *y = w->y + c.wm.title_h / 2; return 1; }
static void type_str(const char *s) { for (; *s; ++s) key(*s == '\n' ? '\n' : *s, 0); }

static void invariants(void) {
    assert(c.text_len >= 0 && c.text_len < COMP_TEXT_MAX && (int)strlen(c.text) == c.text_len);
    assert(strlen(c.note) < COMP_NOTE_MAX && strlen(c.last_line) < COMP_TEXT_MAX);
    for (int p = 0; p < c.wm.count; ++p) { const wm_window *w = &c.wm.win[c.wm.order[p]]; assert(w->x + w->w >= WM_GRAB && w->x <= W - WM_GRAB && w->y >= c.wm.top); }
}
static unsigned long hash_pixels(void) { unsigned long h = 1469598103934665603ul; for (int i = 0; i < W * H; ++i) h = (h ^ region[GUARD + i]) * 1099511628211ul; return h; }
static void frame(const caldera_comp *cc) { caldera_surface s = surf(); caldera_desktop_wallpaper(&s); caldera_comp_render(cc, &s); }

int main(void) {
    region = malloc((size_t)(W * H + 2 * GUARD) * 4); for (int i = 0; i < W * H + 2 * GUARD; ++i) region[i] = 0xDEADBEEFu;
    caldera_comp_init(&c, W, H); caldera_comp_set_status(&c, "TEST");
    assert(c.wm.count == 3 && find("VAULT") && find("FIELD") && find("CLIMATE") && c.wm.focus == find("CLIMATE")->id);

    /* ---- focus: clicking a window raises and focuses it, and the log line names it ---- */
    int x, y; title_point(find("VAULT"), &x, &y);
    unsigned f = send(INPUT_EV_POINTER_DOWN, x, y, 0);
    assert((f & COMP_SCENE) && (f & COMP_NOTE) && c.wm.focus == find("VAULT")->id && strcmp(c.note, "focus VAULT") == 0);
    /* ---- move: dragging the title bar moves the window; the end of the drag reports where it landed ---- */
    int ox = find("VAULT")->x, oy = find("VAULT")->y;
    f = send(INPUT_EV_POINTER_MOVE, x + 30, y + 50, 0); assert((f & COMP_SCENE) && (f & COMP_CURSOR) && c.px == x + 30);
    assert(find("VAULT")->x == ox + 30 && find("VAULT")->y == oy + 50);
    f = send(INPUT_EV_POINTER_UP, x + 30, y + 50, 0); assert((f & COMP_NOTE) && c.drags == 1 && strstr(c.note, "moved VAULT "));
    f = send(INPUT_EV_POINTER_MOVE, 5, 5, 0); assert(f == COMP_CURSOR);                                       /* a plain move only moves the pointer */
    /* ---- resize: the corner ---- */
    { const wm_window *w = find("FIELD"); int rx = w->x + w->w - 6, ry = w->y + w->h - 6, ow = w->w, oh = w->h;
      send(INPUT_EV_POINTER_DOWN, rx, ry, 0); send(INPUT_EV_POINTER_MOVE, rx + 40, ry - 20, 0); f = send(INPUT_EV_POINTER_UP, rx + 40, ry - 20, 0);
      assert(find("FIELD")->w == ow + 40 && find("FIELD")->h == oh - 20 && c.resizes == 1 && (f & COMP_NOTE) && strstr(c.note, "resized FIELD ")); }
    /* ---- other buttons and scroll do nothing to windows ---- */
    title_point(find("CLIMATE"), &x, &y); ox = find("CLIMATE")->x;
    send(INPUT_EV_POINTER_DOWN, x, y, 1); send(INPUT_EV_POINTER_MOVE, x + 90, y, 0); send(INPUT_EV_POINTER_UP, x + 90, y, 1); assert(find("CLIMATE")->x == ox);
    /* ---- close and the dock ---- */
    { const wm_window *w = find("CLIMATE"); int cx = w->x + w->w - 12, cy = w->y + 6; int before = c.wm.count;
      wm_zone z; assert(wm_hit(&c.wm, cx, cy, &z) == w->id && z == WM_ZONE_CLOSE);
      f = send(INPUT_EV_POINTER_DOWN, cx, cy, 0); assert(c.wm.count == before - 1 && !find("CLIMATE") && strcmp(c.note, "closed CLIMATE") == 0 && (f & COMP_NOTE)); send(INPUT_EV_POINTER_UP, cx, cy, 0); }
    /* dock geometry: find the tiles by scanning (the tile for Climate is the seventh) and click it to bring the window back in its home place */
    int tile_x[7] = {0}, found = 0;
    for (int px = 0; px < W && found < 7; ++px) { int t = caldera_desktop_dock_hit(W, H, px, H - 30); if (t >= 0 && !tile_x[t]) { tile_x[t] = px + 1; ++found; } }
    assert(found == 7);
    for (int t = 0; t < 7; ++t) for (int px = tile_x[t] - 1; ; ++px) { int g = caldera_desktop_dock_hit(W, H, px, H - 30); if (g != t) { assert(px - tile_x[t] + 1 >= 10); break; } }   /* each tile is a contiguous band */
    assert(caldera_desktop_dock_hit(W, H, 2, 2) == -1 && caldera_desktop_dock_hit(W, H, tile_x[6] + 5, 2) == -1);
    f = send(INPUT_EV_POINTER_DOWN, tile_x[6] + 3, H - 30, 0);
    assert(find("CLIMATE") && c.wm.focus == find("CLIMATE")->id && (f & COMP_SCENE) && strcmp(c.note, "opened CLIMATE") == 0);
    { int hx, hy, hw, hh; caldera_desktop_default_rect(W, H, "CLIMATE", &hx, &hy, &hw, &hh); assert(find("CLIMATE")->x == hx && find("CLIMATE")->w == hw && find("CLIMATE")->y == hy); }
    send(INPUT_EV_POINTER_DOWN, tile_x[0] + 3, H - 30, 0); assert(c.wm.focus == find("VAULT")->id && strcmp(c.note, "focus VAULT") == 0);       /* an open window is only raised */
    assert(c.wm.count == 3);
    f = send(INPUT_EV_POINTER_DOWN, tile_x[3] + 3, H - 30, 0); assert(f == COMP_NOTE && c.wm.count == 3);                                      /* a tile without a program says so */
    send(INPUT_EV_POINTER_DOWN, 3, H - 3, 0);                                                                                                 /* empty desktop: loses focus */
    assert(c.wm.focus == 0 && strcmp(c.note, "focus desktop") == 0);

    /* ---- alt-tab cycles; shortcuts are not typed ---- */
    int before = c.wm.focus; (void)before;
    f = key('\t', INPUT_MOD_ALT); assert((f & COMP_SCENE) && (f & COMP_NOTE) && c.wm.focus != 0 && strncmp(c.note, "focus ", 6) == 0);
    int a = c.wm.focus; key('\t', INPUT_MOD_ALT); assert(c.wm.focus != a);

    /* ---- typing goes to FIELD only when it has focus ---- */
    send(INPUT_EV_POINTER_DOWN, find("VAULT")->x + 40, find("VAULT")->y + 40, 0); send(INPUT_EV_POINTER_UP, find("VAULT")->x + 40, find("VAULT")->y + 40, 0);
    f = key('x', 0); assert(f == 0 && c.text_len == 0);
    send(INPUT_EV_POINTER_DOWN, find("FIELD")->x + 40, find("FIELD")->y + 80, 0); send(INPUT_EV_POINTER_UP, find("FIELD")->x + 40, find("FIELD")->y + 80, 0);
    assert(c.wm.focus == find("FIELD")->id);
    f = key('h', 0); assert(f == COMP_SCENE && strcmp(c.text, "h") == 0);
    type_str("ello, Caldera"); assert(strcmp(c.text, "hello, Caldera") == 0);
    key('x', INPUT_MOD_CTRL); key('x', INPUT_MOD_ALT); key('x', INPUT_MOD_META); assert(strcmp(c.text, "hello, Caldera") == 0);       /* shortcuts are not text */
    key(8, 0); key(8, 0); assert(strcmp(c.text, "hello, Calde") == 0);
    key('A', INPUT_MOD_SHIFT); assert(strcmp(c.text, "hello, CaldeA") == 0);
    f = key('\n', 0); assert((f & COMP_LINE) && c.lines == 1 && strcmp(c.last_line, "hello, CaldeA") == 0 && strcmp(c.text, "hello, CaldeA\n") == 0);
    type_str("second"); key('\n', 0); assert(c.lines == 2 && strcmp(c.last_line, "second") == 0);
    key('\n', 0); assert(c.lines == 3 && c.last_line[0] == 0);                                                                      /* an empty line is a line */
    key(INPUT_KEY_UP, 0); key(INPUT_KEY_F1, 0); key(0x7f, 0); key(27, 0); assert(strcmp(c.text, "hello, CaldeA\nsecond\n\n") == 0);   /* keys without text change nothing */
    { int n = c.text_len; while (n--) key(8, 0); assert(c.text_len == 0); f = key(8, 0); assert(f == 0); }                           /* backspace on an empty buffer */
    /* the buffer scrolls instead of overflowing */
    for (int i = 0; i < 200; ++i) { type_str("0123456789"); key('\n', 0); invariants(); }
    assert(c.text_len < COMP_TEXT_MAX && c.lines == 203 && strcmp(c.last_line, "0123456789") == 0 && strstr(c.text, "0123456789\n") != 0);
    for (int i = 0; i < 2000; ++i) { key('z', 0); invariants(); }                                                                     /* one huge line */
    assert(c.text_len < COMP_TEXT_MAX);

    /* ---- drawing ---- */
    frame(&c); check_guards();
    unsigned long h1 = hash_pixels();
    key('q', 0); frame(&c); assert(hash_pixels() != h1);                                                                              /* typed text is visible */
    { caldera_comp d = c; wm_move_to(&d.wm, find("VAULT")->id, find("VAULT")->x + 25, find("VAULT")->y + 25); frame(&d); assert(hash_pixels() != h1); }
    frame(&c); unsigned long h2 = hash_pixels(); frame(&c); assert(hash_pixels() == h2);                                              /* drawing is deterministic */
    /* ---- shadows: outside the window body every pixel is exactly the base colour blended with the 14 translucent rings (the straightforward per-pixel definition) ---- */
    { caldera_comp d; caldera_comp_init(&d, W, H); for (int id = 1; id <= 3; ++id) if (id != 2) wm_remove(&d.wm, id);
      wm_move_to(&d.wm, 2, 300, 200); wm_resize_to(&d.wm, 2, 300, 200);
      const wm_window *w = wm_get(&d.wm, 2); int bx = w->x, by = w->y, bw = w->w, bh = w->h;
      caldera_surface s = surf(); caldera_gfx_fill(&s, 0, 0, W, H, 0x808080u);
      caldera_desktop_content none = { "x", 0, 0, 0, 0, 0, 0, 0, 0 }; caldera_desktop_windows(&s, &d.wm, &none);
      uint32_t px1; caldera_surface one = { &px1, 1, 1, 1, 0 };
      for (int yy = by - 20; yy < by + bh + 30; ++yy) { for (int xx = bx - 20; xx < bx + bw + 20; ++xx) {
          if (xx >= bx && xx < bx + bw && yy >= by && yy < by + bh) continue;                          /* the body itself is drawn over the shadow */
          px1 = 0x808080u;
          for (int i = 14; i >= 1; --i) if (xx >= bx - i && xx < bx + bw + i && yy >= by - i + 8 && yy < by + bh + i + 8) caldera_gfx_blend(&one, 0, 0, 1, 1, 0x000000u, (unsigned)(3 + (14 - i) / 2));
          assert(region[GUARD + yy * W + xx] == px1);
      } } check_guards(); }

    /* the cursor: draws only inside its reported rectangle, anywhere (also half off screen), and changes pixels */
    { int pts[][2] = { {10, 10}, {W - 5, H - 5}, {-6, -6}, {W - 1, 0}, {0, H - 1}, {300, 200}, {-100, 50}, {5000, 5000} };
      for (unsigned i = 0; i < sizeof pts / sizeof pts[0]; ++i) {
          caldera_comp d = c; d.px = pts[i][0]; d.py = pts[i][1]; frame(&d); static uint32_t before_px[W * H]; memcpy(before_px, region + GUARD, sizeof before_px);
          caldera_surface s = surf(); caldera_comp_draw_cursor(&d, &s); check_guards();
          int rx, ry, rw, rh; caldera_comp_cursor_rect(&d, &rx, &ry, &rw, &rh); int changed = 0;
          for (int yy = 0; yy < H; ++yy) for (int xx = 0; xx < W; ++xx) if (before_px[yy * W + xx] != region[GUARD + yy * W + xx]) { ++changed; assert(xx >= rx && xx < rx + rw && yy >= ry && yy < ry + rh); }
          assert(rw == 0 || rh == 0 || (rx >= 0 && ry >= 0 && rx + rw <= W && ry + rh <= H));                                                                  /* the rectangle stays on screen */
          if (rw > 3 && rh > 3) assert(changed > 0); else assert(rw >= 0 && rh >= 0);
      } }

    /* ---- user programs' windows: they appear, get pointer and key events in body coordinates, draw their own pixels, and close from either side ---- */
    { static winsrv srv; winsrv_init(&srv, cal_alloc, cal_free); caldera_comp d; caldera_comp_init(&d, W, H); caldera_comp_set_winsrv(&d, &srv);
      uint32_t cid = winsrv_create(&srv, 42, 200, 120, "CLIENT"); assert(cid && caldera_comp_sync_clients(&d) == 1 && d.wm.count == 4 && !caldera_comp_sync_clients(&d));
      assert(d.ncl == 1 && !strcmp(wm_get(&d.wm, d.cl[0].wm_id)->title, "CLIENT") && d.wm.focus == d.cl[0].wm_id);
      const wm_window *w = wm_get(&d.wm, d.cl[0].wm_id); int bx = w->x + 1, by = w->y + d.wm.title_h + 1;
      input_event ev = { INPUT_EV_POINTER_DOWN, bx + 30, by + 20, 0, 0, 0, 0 }; unsigned f = caldera_comp_handle(&d, &ev); assert((f & COMP_NOTE) && d.capture == cid);
      win_event o; assert(winsrv_pop_event(&srv, cid, 42, &o) == 1 && o.kind == WIN_EV_FOCUS && o.button_or_key == 1);      /* told at once that it has the focus */
      assert(winsrv_pop_event(&srv, cid, 42, &o) == 1 && o.kind == WIN_EV_POINTER_DOWN && o.x == 30 && o.y == 20 && o.button_or_key == 0);
      ev.kind = INPUT_EV_POINTER_MOVE; ev.x = bx + 500; ev.y = by - 50; caldera_comp_handle(&d, &ev); assert(winsrv_pop_event(&srv, cid, 42, &o) == 1 && o.kind == WIN_EV_POINTER_MOVE && o.x == 500 && o.y == -50);   /* the drag stays with the client even outside it */
      ev.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &ev); assert(winsrv_pop_event(&srv, cid, 42, &o) == 1 && o.kind == WIN_EV_POINTER_UP && !d.capture);
      { input_event k = { INPUT_EV_KEY, 0, 0, 0, 0, 'q', INPUT_MOD_SHIFT }; assert(caldera_comp_handle(&d, &k) == 0); assert(winsrv_pop_event(&srv, cid, 42, &o) == 1 && o.kind == WIN_EV_KEY && o.button_or_key == 'q' && o.mods == INPUT_MOD_SHIFT); }
      /* the client's picture is what is drawn in its body */
      { for (int i = 0; i < 200 * 120; ++i) winsrv_get(&srv, cid, 42)->px[i] = 0xFF0000u; caldera_surface sf = surf(); caldera_gfx_fill(&sf, 0, 0, W, H, 0x808080u); caldera_comp_render(&d, &sf);
        assert(region[GUARD + (by + 60) * W + bx + 100] == 0xFF0000u && region[GUARD + (by + 119) * W + bx + 199] == 0xFF0000u); check_guards(); }
      /* the user drags the corner: the program is told the new size once the drag is over, and only if it changed */
      { const wm_window *w3 = wm_get(&d.wm, d.cl[0].wm_id); int cx0 = w3->x + w3->w - 6, cy0 = w3->y + w3->h - 6; input_event r0 = { INPUT_EV_POINTER_DOWN, cx0, cy0, 0, 0, 0, 0 };
        caldera_comp_handle(&d, &r0); r0.kind = INPUT_EV_POINTER_MOVE; r0.x += 40; r0.y += 30; caldera_comp_handle(&d, &r0); caldera_comp_sync_clients(&d); assert(winsrv_pop_event(&srv, cid, 42, &o) == 0);   /* mid-drag: nothing yet */
        r0.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &r0); assert(caldera_comp_sync_clients(&d) == 0);
        w3 = wm_get(&d.wm, d.cl[0].wm_id); assert(winsrv_pop_event(&srv, cid, 42, &o) == 1 && o.kind == WIN_EV_RESIZE && o.x == w3->w - 2 && o.y == w3->h - d.wm.title_h - 2 && o.x == 240 && o.y == 150 + 0);
        assert(winsrv_pop_event(&srv, cid, 42, &o) == 0); caldera_comp_sync_clients(&d); assert(winsrv_pop_event(&srv, cid, 42, &o) == 0); }
      /* the program resizes its own picture (a viewer opening a bigger image): the window follows, and the program is not told it was resized */
      { while (winsrv_pop_event(&srv, cid, 42, &o) == 1) {} const wm_window *wr = wm_get(&d.wm, d.cl[0].wm_id); int ow = wr->w, oh = wr->h, ox0 = wr->x, oy0 = wr->y;
        assert(winsrv_resize(&srv, cid, 42, 400, 300) && caldera_comp_sync_clients(&d) == 1); wr = wm_get(&d.wm, d.cl[0].wm_id);
        assert(wr->w == 402 && wr->h == 300 + d.wm.title_h + 2 && (wr->w != ow || wr->h != oh) && winsrv_pop_event(&srv, cid, 42, &o) == 0 && !caldera_comp_sync_clients(&d) && winsrv_pop_event(&srv, cid, 42, &o) == 0);
        assert(winsrv_resize(&srv, cid, 42, 200, 120) && caldera_comp_sync_clients(&d) == 1 && wm_get(&d.wm, d.cl[0].wm_id)->w == 202 && winsrv_pop_event(&srv, cid, 42, &o) == 0);
        assert(winsrv_resize(&srv, cid, 42, WIN_MAX_W, WIN_MAX_H) && caldera_comp_sync_clients(&d) == 1 && wm_get(&d.wm, d.cl[0].wm_id)->w <= W && winsrv_pop_event(&srv, cid, 42, &o) == 0);        /* bigger than the screen: clamped, still no event */
        assert(winsrv_resize(&srv, cid, 42, 202, 160) && caldera_comp_sync_clients(&d) == 1 && winsrv_resize(&srv, cid, 42, 202, 180) && caldera_comp_sync_clients(&d) == 1 && wm_get(&d.wm, d.cl[0].wm_id)->h == 180 + d.wm.title_h + 2);      /* a change of height alone is followed too */
        assert(winsrv_resize(&srv, cid, 42, 240, 150) && caldera_comp_sync_clients(&d) == 1); while (winsrv_pop_event(&srv, cid, 42, &o) == 1) {} wm_move_to(&d.wm, d.cl[0].wm_id, ox0, oy0); }
      /* a click on its title bar moves the window and sends the client nothing; FIELD gets no typing while the client is focused */
      { input_event t = { INPUT_EV_POINTER_DOWN, bx + 20, by - 8, 0, 0, 0, 0 }; caldera_comp_handle(&d, &t); assert(winsrv_pop_event(&srv, cid, 42, &o) == 0 && !d.capture); t.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &t); }
      /* closing from the title bar closes it in the server too; a client closing its own window removes it from the screen */
      { const wm_window *w2 = wm_get(&d.wm, d.cl[0].wm_id); input_event cx = { INPUT_EV_POINTER_DOWN, w2->x + w2->w - 12, w2->y + 6, 0, 0, 0, 0 }; wm_zone z; assert(wm_hit(&d.wm, cx.x, cx.y, &z) == w2->id && z == WM_ZONE_CLOSE);
        caldera_comp_handle(&d, &cx);                                                                           /* the first click on the close box is only a request ... */
        assert(caldera_comp_sync_clients(&d) == 0 && winsrv_get(&srv, cid, WIN_ANY_OWNER) && d.wm.count == 4 && winsrv_pop_event(&srv, cid, 42, &o) == 1 && o.kind == WIN_EV_CLOSE);
        caldera_comp_handle(&d, &cx);                                                                           /* ... a second one while it is pending closes the window by force */
        assert(caldera_comp_sync_clients(&d) == 1 && !winsrv_get(&srv, cid, WIN_ANY_OWNER) && d.wm.count == 3 && d.ncl == 0 && winsrv_pop_event(&srv, cid, 42, &o) == -1); }
      uint32_t c2 = winsrv_create(&srv, 43, 100, 100, "TWO"); caldera_comp_sync_clients(&d); assert(d.wm.count == 4); winsrv_close(&srv, c2, 43); assert(caldera_comp_sync_clients(&d) == 1 && d.wm.count == 3);
      uint32_t c3 = winsrv_create(&srv, 44, 100, 100, "THREE"); caldera_comp_sync_clients(&d); assert(winsrv_close_owner(&srv, 44) == 1 && caldera_comp_sync_clients(&d) == 1 && d.wm.count == 3); (void)c3;       /* its process died */
      for (uint32_t ow = 1; ow < 100; ++ow) winsrv_close_owner(&srv, ow); assert(cal_live == 0); }
    /* ---- scroll, focus, close requests and window roles ---- */
    { static winsrv srv; winsrv_init(&srv, cal_alloc, cal_free); caldera_comp d; caldera_comp_init(&d, W, H); caldera_comp_set_winsrv(&d, &srv);
      win_event o;
      uint32_t a = winsrv_create(&srv, 50, 200, 120, "ALPHA"), b = winsrv_create(&srv, 51, 200, 120, "BETA"); caldera_comp_sync_clients(&d);
      assert(winsrv_pop_event(&srv, a, 50, &o) == 0);                                                  /* both appeared in one frame: only the one that ended up with the focus hears about it */
      assert(winsrv_pop_event(&srv, b, 51, &o) == 1 && o.kind == WIN_EV_FOCUS && o.button_or_key == 1 && winsrv_pop_event(&srv, b, 51, &o) == 0);
      const wm_window *wa = wm_get(&d.wm, d.cl[0].wm_id), *wb = wm_get(&d.wm, d.cl[1].wm_id);
      /* a click on the other window moves the focus and says so to both; Alt-Tab does the same */
      { input_event e = { INPUT_EV_POINTER_DOWN, wa->x + 30, wa->y + d.wm.title_h + 30, 0, 0, 0, 0 }; if (wm_hit(&d.wm, e.x, e.y, 0) != wa->id) { e.x = wa->x + 5; e.y = wa->y + d.wm.title_h + 5; }
        caldera_comp_handle(&d, &e); e.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &e);
        assert(d.wm.focus == wa->id); assert(winsrv_pop_event(&srv, b, 51, &o) == 1 && o.kind == WIN_EV_FOCUS && o.button_or_key == 0);
        assert(winsrv_pop_event(&srv, a, 50, &o) == 1 && o.kind == WIN_EV_POINTER_DOWN); assert(winsrv_pop_event(&srv, a, 50, &o) == 1 && o.kind == WIN_EV_FOCUS && o.button_or_key == 1);
        while (winsrv_pop_event(&srv, a, 50, &o) == 1) {} }
      { input_event k = { INPUT_EV_KEY, 0, 0, 0, 0, '\t', INPUT_MOD_ALT }; caldera_comp_handle(&d, &k); assert(d.wm.focus != wa->id && d.wm.focus != wb->id && winsrv_pop_event(&srv, a, 50, &o) == 1 && o.kind == WIN_EV_FOCUS && o.button_or_key == 0 && winsrv_pop_event(&srv, b, 51, &o) == 0); }   /* Alt-Tab went to a built-in window */
      /* the wheel goes to the window under the pointer, not the focused one, in body coordinates; over a title bar or the desktop nobody gets it */
      { while (winsrv_pop_event(&srv, a, 50, &o) == 1) {} while (winsrv_pop_event(&srv, b, 51, &o) == 1) {}
        wm_raise(&d.wm, wa->id); caldera_comp_sync_clients(&d); while (winsrv_pop_event(&srv, a, 50, &o) == 1) {} while (winsrv_pop_event(&srv, b, 51, &o) == 1) {}              /* ALPHA in front, so its whole body can be pointed at */
        wm_zone z; int px = -1, py = -1; for (int yy = wa->y + d.wm.title_h + 2; yy < wa->y + wa->h - 20 && px < 0; yy += 3) for (int xx = wa->x + 3; xx < wa->x + wa->w - 20; xx += 3) if (wm_hit(&d.wm, xx, yy, &z) == wa->id && z == WM_ZONE_BODY) { px = xx; py = yy; break; }
        assert(px >= 0);                       /* a spot of ALPHA that BETA does not cover */
        { input_event s = { INPUT_EV_SCROLL, px, py, 0, -3, 0, INPUT_MOD_CTRL }; assert(caldera_comp_handle(&d, &s) == 0);
          assert(winsrv_pop_event(&srv, a, 50, &o) == 1 && o.kind == WIN_EV_SCROLL && o.button_or_key == -3 && o.x == px - (wa->x + 1) && o.y == py - (wa->y + d.wm.title_h + 1) && o.mods == INPUT_MOD_CTRL && winsrv_pop_event(&srv, b, 51, &o) == 0); }
        input_event st = { INPUT_EV_SCROLL, wa->x + 40, wa->y + 3, 0, 1, 0, 0 }; caldera_comp_handle(&d, &st); assert(winsrv_pop_event(&srv, a, 50, &o) == 0);        /* title bar */
        { int rx = wa->x + wa->w - 6, ry = wa->y + wa->h - 6; if (wm_hit(&d.wm, rx, ry, &z) == wa->id && z == WM_ZONE_RESIZE) { input_event sr = { INPUT_EV_SCROLL, rx, ry, 0, 2, 0, 0 }; caldera_comp_handle(&d, &sr); assert(winsrv_pop_event(&srv, a, 50, &o) == 1 && o.kind == WIN_EV_SCROLL && o.button_or_key == 2); } }   /* the resize corner is still body for the wheel */
        input_event sd = { INPUT_EV_SCROLL, 2, H - 2, 0, 1, 0, 0 }; caldera_comp_handle(&d, &sd); assert(winsrv_pop_event(&srv, a, 50, &o) == 0 && winsrv_pop_event(&srv, b, 51, &o) == 0); }
      /* a window that goes away passes the focus on and tells the new owner */
      { wm_raise(&d.wm, wb->id); caldera_comp_sync_clients(&d); assert(winsrv_pop_event(&srv, b, 51, &o) == 1 && o.kind == WIN_EV_FOCUS && o.button_or_key == 1);
        wm_raise(&d.wm, wa->id); caldera_comp_sync_clients(&d); while (winsrv_pop_event(&srv, a, 50, &o) == 1) {} while (winsrv_pop_event(&srv, b, 51, &o) == 1) {}
        winsrv_close(&srv, a, 50); caldera_comp_sync_clients(&d); assert(d.cl[0].cid == b && d.wm.focus == d.cl[0].wm_id && winsrv_pop_event(&srv, b, 51, &o) == 1 && o.kind == WIN_EV_FOCUS && o.button_or_key == 1); }      /* the focus passes to the next window, which is told */
      for (uint32_t ow = 1; ow < 100; ++ow) winsrv_close_owner(&srv, ow); caldera_comp_sync_clients(&d);
      /* roles: a bar replaces the built-in top bar, a dock the built-in dock (and its clicks), a popup is dismissed by a click elsewhere, a dialog blocks everything else */
      uint32_t app = winsrv_create(&srv, 60, 300, 200, "APP"), bar = winsrv_create(&srv, 61, W, 30, "BAR"), dock = winsrv_create(&srv, 62, 120, 50, "DOCK");
      for (int i = 0; i < W * 30; ++i) winsrv_get(&srv, bar, 61)->px[i] = 0x00FF00u;
      for (int i = 0; i < 120 * 50; ++i) winsrv_get(&srv, dock, 62)->px[i] = 0x0000FFu;
      caldera_comp_sync_clients(&d);
      assert(winsrv_set_role(&srv, bar, 61, 1, 0, 0) && winsrv_set_role(&srv, dock, 62, 2, 0, 0) && !winsrv_set_role(&srv, bar, 99, 1, 0, 0) && !winsrv_set_role(&srv, bar, 61, 7, 0, 0) && !winsrv_set_role(&srv, app, 60, -1, 0, 0));
      caldera_comp_sync_clients(&d);
      assert(d.wm.top >= 30 && wm_has_role(&d.wm, WM_ROLE_BAR) && wm_has_role(&d.wm, WM_ROLE_DOCK));
      { win_event re; int resized = 0; for (uint32_t id = bar; id <= dock; ++id) for (uint32_t ow = 61; ow <= 62; ++ow) { while (winsrv_pop_event(&srv, id, ow, &re) == 1) resized |= re.kind == WIN_EV_RESIZE; } assert(!resized); }       /* chromeless pictures are never resized by the window manager */
      { caldera_surface sf = surf(); caldera_gfx_fill(&sf, 0, 0, W, H, 0x808080u); caldera_comp_render(&d, &sf);
        assert(region[GUARD + 5 * W + 100] == 0x00FF00u && region[GUARD + 15 * W + W - 3] == 0x00FF00u);                                  /* the program's bar is the top bar */
        const wm_window *dk = wm_get(&d.wm, wm_has_role(&d.wm, WM_ROLE_DOCK)); assert(region[GUARD + (dk->y + 10) * W + dk->x + 10] == 0x0000FFu);
        assert(region[GUARD + 40 * W + 3] != 0x00FF00u);
        assert(region[GUARD + (H - 20) * W + dk->x - 10] == 0x808080u && region[GUARD + (H - 20) * W + dk->x + dk->w + 10] == 0x808080u);          /* the built-in dock is not drawn around it */
        assert(region[GUARD + (dk->y + 1) * W + dk->x + 1] == 0x0000FFu && region[GUARD + (dk->y + dk->h - 1) * W + dk->x + dk->w - 1] == 0x0000FFu);   /* and the picture fills the whole window, edge to edge */
        assert(region[GUARD + (dk->y + dk->h / 2) * W + dk->x + dk->w / 2] == 0x0000FFu);                                                                  /* nothing is drawn over it */
        check_guards(); }
      /* a click on the program's dock reaches the program in its own coordinates, and the built-in dock tile positions no longer open the built-in windows */
      { const wm_window *dk = wm_get(&d.wm, wm_has_role(&d.wm, WM_ROLE_DOCK)); int before = d.wm.count; int hx = dk->x + 20, hy = dk->y + 7; for (int yy = dk->y; yy < dk->y + dk->h; ++yy) for (int xx = dk->x; xx < dk->x + dk->w; ++xx) if (caldera_desktop_dock_hit(W, H, xx, yy) >= 0) { hx = xx; hy = yy; yy = H; break; }
        assert(caldera_desktop_dock_hit(W, H, hx, hy) >= 0);                                                                        /* a spot where the built-in dock has a tile: the program's dock gets the click instead */
        input_event e = { INPUT_EV_POINTER_DOWN, hx, hy, 0, 0, 0, 0 };
        caldera_comp_handle(&d, &e); win_event q; int got = 0; while (winsrv_pop_event(&srv, dock, 62, &q) == 1) if (q.kind == WIN_EV_POINTER_DOWN) { assert(q.x == hx - dk->x && q.y == hy - dk->y); got = 1; } assert(got && d.wm.count == before);
        e.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &e);
        int ox = -1, oy = -1; for (int yy = 0; yy < H && ox < 0; ++yy) for (int xx = 0; xx < W; ++xx) if (caldera_desktop_dock_hit(W, H, xx, yy) >= 0 && wm_hit(&d.wm, xx, yy, 0) == 0) { ox = xx; oy = yy; break; }
        assert(ox >= 0);
        { int n0 = d.wm.count, f0 = d.wm.focus; d.note[0] = 0; input_event o2 = { INPUT_EV_POINTER_DOWN, ox, oy, 0, 0, 0, 0 }; caldera_comp_handle(&d, &o2); assert(d.wm.count == n0 && !strstr(d.note, "dock tile") && !strstr(d.note, "VAULT") && !strstr(d.note, "FIELD") && !strstr(d.note, "CLIMATE")); (void)f0; o2.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &o2); } }     /* a built-in tile that the program's dock does not cover is not live either */
      /* a popup */
      { uint32_t pop = winsrv_create(&srv, 63, 120, 80, "MENU"); caldera_comp_sync_clients(&d); assert(winsrv_set_role(&srv, pop, 63, 3, 400, 300)); caldera_comp_sync_clients(&d);
        const wm_window *pw = wm_get(&d.wm, wm_has_role(&d.wm, WM_ROLE_POPUP)); assert(pw && pw->x == 400 && pw->y == 300 && pw->w == 120 && pw->h == 80);
        win_event q; while (winsrv_pop_event(&srv, pop, 63, &q) == 1) {}
        input_event e = { INPUT_EV_POINTER_DOWN, 410, 310, 0, 0, 0, 0 }; caldera_comp_handle(&d, &e); int ok = 0; while (winsrv_pop_event(&srv, pop, 63, &q) == 1) if (q.kind == WIN_EV_POINTER_DOWN) { assert(q.x == 10 && q.y == 10); ok = 1; } assert(ok);   /* no frame: coordinates start at its corner */
        e.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &e); while (winsrv_pop_event(&srv, pop, 63, &q) == 1) {}
        e.kind = INPUT_EV_POINTER_DOWN; e.x = 700; e.y = 500;                                                                                         /* a click on empty desktop */
        caldera_comp_handle(&d, &e); caldera_comp_sync_clients(&d); int closed = 0; while (winsrv_pop_event(&srv, pop, 63, &q) == 1) closed |= q.kind == WIN_EV_CLOSE; assert(closed && d.wm.dismissed == 0);
        e.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &e);
        { const wm_window *aw = wm_get(&d.wm, d.cl[0].wm_id); input_event e2 = { INPUT_EV_POINTER_DOWN, aw->x + 20, aw->y + d.wm.title_h + 20, 0, 0, 0, 0 };    /* a click on another program's body also dismisses it, and is not delivered there */
          win_event qa; while (winsrv_pop_event(&srv, app, 60, &qa) == 1) {} while (winsrv_pop_event(&srv, pop, 63, &q) == 1) {}
          caldera_comp_handle(&d, &e2); caldera_comp_sync_clients(&d); int dm = 0; while (winsrv_pop_event(&srv, pop, 63, &q) == 1) dm |= q.kind == WIN_EV_CLOSE;
          int delivered = 0; while (winsrv_pop_event(&srv, app, 60, &qa) == 1) delivered |= qa.kind == WIN_EV_POINTER_DOWN; assert(dm && !delivered);
          e2.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &e2); }
        winsrv_close(&srv, pop, 63); caldera_comp_sync_clients(&d); }
      /* a dialog */
      { uint32_t dlg = winsrv_create(&srv, 64, 260, 140, "ASK"); caldera_comp_sync_clients(&d); assert(winsrv_set_role(&srv, dlg, 64, 4, 0, 0)); caldera_comp_sync_clients(&d);
        int mid = wm_has_role(&d.wm, WM_ROLE_MODAL); assert(mid && d.wm.focus == mid);
        win_event qa, qd; while (winsrv_pop_event(&srv, app, 60, &qa) == 1) {} while (winsrv_pop_event(&srv, dlg, 64, &qd) == 1) {}
        const wm_window *aw = wm_get(&d.wm, d.cl[0].wm_id); input_event e = { INPUT_EV_POINTER_DOWN, aw->x + 20, aw->y + d.wm.title_h + 20, 0, 0, 0, 0 };
        if (wm_hit(&d.wm, e.x, e.y, 0) == mid) { e.x = 5; e.y = H - 5; }
        int f0 = d.wm.focus; caldera_comp_handle(&d, &e); assert(d.wm.focus == f0 && !d.capture && winsrv_pop_event(&srv, app, 60, &qa) == 0);                       /* blocked */
        e.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &e);
        const wm_window *dw = wm_get(&d.wm, mid); input_event in = { INPUT_EV_POINTER_DOWN, dw->x + 30, dw->y + d.wm.title_h + 20, 0, 0, 0, 0 };
        caldera_comp_handle(&d, &in); int got = 0; while (winsrv_pop_event(&srv, dlg, 64, &qd) == 1) got |= qd.kind == WIN_EV_POINTER_DOWN; assert(got);                  /* the dialog itself works */
        in.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &in);
        winsrv_close(&srv, dlg, 64); caldera_comp_sync_clients(&d); assert(!wm_has_role(&d.wm, WM_ROLE_MODAL)); }
      /* a second bar is refused; the program that asked keeps a normal window; giving the role back restores the built-in bar */
      { uint32_t bar2 = winsrv_create(&srv, 65, W, 30, "BAR2"); caldera_comp_sync_clients(&d); assert(winsrv_set_role(&srv, bar2, 65, 1, 0, 0)); caldera_comp_sync_clients(&d);
        assert(winsrv_get(&srv, bar2, 65)->role == 0 && wm_get(&d.wm, d.cl[d.ncl - 1].wm_id)->role == WM_ROLE_NORMAL && wm_has_role(&d.wm, WM_ROLE_BAR) == d.cl[1].wm_id); winsrv_close(&srv, bar2, 65); caldera_comp_sync_clients(&d); }
      winsrv_close(&srv, bar, 61); caldera_comp_sync_clients(&d); assert(!wm_has_role(&d.wm, WM_ROLE_BAR) && d.wm.top == d.wm.top0);
      { caldera_surface sf = surf(); caldera_gfx_fill(&sf, 0, 0, W, H, 0x808080u); caldera_comp_render(&d, &sf); assert(region[GUARD + 5 * W + 100] != 0x00FF00u); }
      for (uint32_t ow = 1; ow < 100; ++ow) winsrv_close_owner(&srv, ow); assert(cal_live == 0); }
    /* ---- fuzz: random input never breaks the window manager or the text buffer, and drawing stays inside the surface ---- */
    srand(11); caldera_comp_init(&c, W, H);
    for (long i = 0; i < 400000; ++i) {
        int k = rand() % 9; input_event e;
        if (k < 3) e = ev(INPUT_EV_POINTER_MOVE, rand() % W, rand() % H, 0, 0, 0);
        else if (k < 5) e = ev(INPUT_EV_POINTER_DOWN, rand() % W, rand() % H, rand() % 3, 0, 0);
        else if (k < 7) e = ev(INPUT_EV_POINTER_UP, rand() % W, rand() % H, rand() % 3, 0, 0);
        else if (k == 7) e = ev(INPUT_EV_KEY, 0, 0, 0, rand() % 3 ? 32 + rand() % 95 : rand() % 300, rand() % 32);
        else e = ev(INPUT_EV_SCROLL, rand() % W, rand() % H, 0, 0, 0);
        caldera_comp_handle(&c, &e); invariants();
        if (i % 20000 == 0) { frame(&c); caldera_surface s = surf(); caldera_comp_draw_cursor(&c, &s); check_guards(); }
    }
    printf("compositor test passed\n");
    free(region);
    return 0;
}
