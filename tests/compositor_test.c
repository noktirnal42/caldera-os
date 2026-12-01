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
      caldera_desktop_content none = { "x", 0, 0, 0, 0, 0, 0 }; caldera_desktop_windows(&s, &d.wm, &none);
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
      win_event o; assert(winsrv_pop_event(&srv, cid, 42, &o) == 1 && o.kind == WIN_EV_POINTER_DOWN && o.x == 30 && o.y == 20 && o.button_or_key == 0);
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
      /* a click on its title bar moves the window and sends the client nothing; FIELD gets no typing while the client is focused */
      { input_event t = { INPUT_EV_POINTER_DOWN, bx + 20, by - 8, 0, 0, 0, 0 }; caldera_comp_handle(&d, &t); assert(winsrv_pop_event(&srv, cid, 42, &o) == 0 && !d.capture); t.kind = INPUT_EV_POINTER_UP; caldera_comp_handle(&d, &t); }
      /* closing from the title bar closes it in the server too; a client closing its own window removes it from the screen */
      { const wm_window *w2 = wm_get(&d.wm, d.cl[0].wm_id); input_event cx = { INPUT_EV_POINTER_DOWN, w2->x + w2->w - 12, w2->y + 6, 0, 0, 0, 0 }; wm_zone z; assert(wm_hit(&d.wm, cx.x, cx.y, &z) == w2->id && z == WM_ZONE_CLOSE);
        caldera_comp_handle(&d, &cx); assert(caldera_comp_sync_clients(&d) == 1 && !winsrv_get(&srv, cid, WIN_ANY_OWNER) && d.wm.count == 3 && d.ncl == 0 && winsrv_pop_event(&srv, cid, 42, &o) == -1); }
      uint32_t c2 = winsrv_create(&srv, 43, 100, 100, "TWO"); caldera_comp_sync_clients(&d); assert(d.wm.count == 4); winsrv_close(&srv, c2, 43); assert(caldera_comp_sync_clients(&d) == 1 && d.wm.count == 3);
      uint32_t c3 = winsrv_create(&srv, 44, 100, 100, "THREE"); caldera_comp_sync_clients(&d); assert(winsrv_close_owner(&srv, 44) == 1 && caldera_comp_sync_clients(&d) == 1 && d.wm.count == 3); (void)c3;       /* its process died */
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
