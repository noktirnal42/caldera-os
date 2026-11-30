#include "gfx.h"
#include "wm.h"
/* The Caldera desktop scene, composed after the design target in docs/design/caldera-moodboard.png (the Strata workspace): a geothermal wallpaper,
 * a top bar with the broken-ring mark, the STRATA label and the workspace tabs, three dark windows (Vault, Field, Climate) and the command dock.
 * It is a static composition (a preview of the visual language), not a window system: nothing here reacts to input yet, and the window contents are
 * sample text. Layout is integer arithmetic relative to the surface size; the font is the built-in 5x7. */
#define WIN_BODY 0x0E1012u
#define SEAM 0x3A3F42u

typedef enum { ICON_VAULT, ICON_FIELD, ICON_CUBE, ICON_IMAGE, ICON_PLAY, ICON_GEAR, ICON_CLIMATE, ICON_SEARCH } icon_t;

static void icon(const caldera_surface *s, icon_t k, int x, int y, int n, uint32_t c) {         /* n x n box; simple, carved line-work */
    int u = n / 8 < 1 ? 1 : n / 8;
    switch (k) {
    case ICON_VAULT:                                                                              /* three stacked layers */
        for (int i = 0; i < 3; ++i) { int yy = y + n / 8 + i * (n * 3 / 8); caldera_gfx_fill(s, x + n / 8, yy + n / 8, n * 3 / 4, u, c); caldera_gfx_fill(s, x + n / 8 + i, yy, n * 3 / 4 - 2 * i, u, c); caldera_gfx_vline(s, x + n / 8, yy, n / 8 + u, c); caldera_gfx_vline(s, x + n * 7 / 8 - 1, yy, n / 8 + u, c); }
        break;
    case ICON_FIELD:                                                                              /* an open book */
        caldera_gfx_rect(s, x + n / 8, y + n / 5, n * 3 / 8, n * 3 / 5, u, c); caldera_gfx_rect(s, x + n / 2, y + n / 5, n * 3 / 8, n * 3 / 5, u, c); break;
    case ICON_CUBE: caldera_gfx_rect(s, x + n / 4, y + n / 4, n / 2, n / 2, u, c); caldera_gfx_rect(s, x + n * 3 / 8, y + n / 8, n / 2, n / 2, u, c); break;
    case ICON_IMAGE: caldera_gfx_rect(s, x + n / 8, y + n / 5, n * 3 / 4, n * 3 / 5, u, c); caldera_gfx_fill(s, x + n / 4, y + n * 3 / 5, n / 4, u, c); caldera_gfx_fill(s, x + n / 2, y + n / 2, n / 4, u, c); break;
    case ICON_PLAY: for (int i = 0; i < n * 5 / 8; ++i) { int hgt = i < n * 5 / 16 ? i : n * 5 / 8 - i; caldera_gfx_fill(s, x + n / 4 + i, y + n / 2 - hgt, 1, hgt * 2 + 1, c); } break;
    case ICON_GEAR: caldera_gfx_ring(s, x + n / 2, y + n / 2, n / 4, n * 3 / 8, 0, 0, c); caldera_gfx_fill(s, x + n / 2 - u, y + n / 16, 2 * u, n / 8, c); caldera_gfx_fill(s, x + n / 2 - u, y + n * 7 / 8 - 1, 2 * u, n / 8, c); caldera_gfx_fill(s, x + n / 16, y + n / 2 - u, n / 8, 2 * u, c); caldera_gfx_fill(s, x + n * 7 / 8 - 1, y + n / 2 - u, n / 8, 2 * u, c); break;
    case ICON_CLIMATE: for (int i = 0; i < 3; ++i) for (int j = 0; j < n * 3 / 4; ++j) caldera_gfx_fill(s, x + n / 8 + j, y + n / 4 + i * (n / 4) + ((j / (n / 6 + 1)) & 1 ? 1 : 0), 1, u, c); break;
    case ICON_SEARCH: caldera_gfx_ring(s, x + n * 3 / 8, y + n * 3 / 8, n / 4, n / 4 + u, 0, 0, c); for (int i = 0; i < n / 4; ++i) caldera_gfx_fill(s, x + n * 5 / 8 + i, y + n * 5 / 8 + i, u, u, c); break;
    }
}

static void window(const caldera_surface *s, int x, int y, int w, int h, const char *title, icon_t k, int sc, int focused) {
    /* a soft shadow: stacked translucent black rings that fall off with distance, offset downward as if the light were above */
    for (int i = 14; i >= 1; i -= 1) {
        int a = 3 + (14 - i) / 2;
        caldera_gfx_blend(s, x - i, y - i + 8, w + 2 * i, h + 2 * i, 0x000000u, (unsigned)a);
    }
    caldera_gfx_blend(s, x, y, w, h, WIN_BODY, 235);
    /* glass sheen: a bright edge along the top and a light that fades over the title bar */
    for (int i = 0; i < 18; ++i) caldera_gfx_blend(s, x + 1, y + 1 + i, w - 2, 1, 0xFFFFFFu, (unsigned)(14 - i * 14 / 18));
    caldera_gfx_blend(s, x + 1, y + 1, w - 2, 1, 0xFFD2B0u, 40);
    caldera_gfx_rect(s, x, y, w, h, 1, focused ? 0x6A3B24u : SEAM);
    int tb = 10 * sc + 10;
    caldera_gfx_hline(s, x, y + tb, w, SEAM);
    icon(s, k, x + 8 * sc, y + (tb - 9 * sc) / 2, 9 * sc, CAL_EMBER);
    caldera_gfx_text(s, x + 22 * sc, y + (tb - 7 * sc) / 2, title, (unsigned)sc, 2 * sc, CAL_FUMAROLE);
    int title_end = x + 22 * sc + caldera_gfx_text_width(title, (unsigned)sc, 2 * sc);
    for (int i = 0; i < 3; ++i) { int bx = x + w - (3 - i) * 12 * sc; if (bx > title_end + 6 * sc) caldera_gfx_rect(s, bx, y + (tb - 6 * sc) / 2, 6 * sc, 6 * sc, 1, CAL_ASH); }   /* controls only where they fit */
}

/* The sample contents of the three preview windows, drawn inside whatever rectangle the window manager gave them. */
static void draw_vault(const caldera_surface *s, int x, int y, int w, int h, int sc, int lh, int tb) {
    /* Vault: the strata sidebar and the layer list */
    { int sx = x + 8 * sc, sy = y + tb + 8 * sc, side = w * 28 / 100;
      caldera_gfx_text(s, sx, sy, "STRATA", (unsigned)sc, 1, CAL_ASH); sy += lh + 2;
      static const char *items[] = { "Root", "Projects", "Research", "Media", "Archives" };
      for (int i = 0; i < 5 && sy + 8 * sc < y + h; ++i, sy += lh + 2 * sc) {
          if (i == 1) { caldera_gfx_fill(s, x + 2, sy - 3, side + 10 * sc, lh + 2, 0x2A1A12u); caldera_gfx_fill(s, x + 2, sy - 3, 2 * sc, lh + 2, CAL_EMBER); }
          caldera_gfx_text(s, sx + 4 * sc, sy, items[i], (unsigned)sc, 0, i == 1 ? CAL_FUMAROLE : CAL_ASH);
      }
      int px = x + side + 14 * sc, py = y + tb + 8 * sc;
      caldera_gfx_vline(s, px - 6 * sc, y + tb + 1, h - tb - 2, SEAM);
      caldera_gfx_text(s, px, py, "Caldera", (unsigned)sc, 0, CAL_FUMAROLE); py += lh + 2;
      caldera_gfx_text(s, px, py, "Strata - 4 layers", (unsigned)sc, 0, CAL_ASH); py += lh * 2;
      static const char *rows[] = { "Design", "Engineering", "Research", "Origin" };
      static const uint32_t tints[] = { CAL_EMBER, CAL_MAGMA, CAL_MINERAL, CAL_ASH };
      for (int i = 0; i < 4 && py + 10 * sc < y + h; ++i, py += lh * 2 + 4 * sc) {
          caldera_gfx_fill(s, px, py, 14 * sc, 10 * sc, tints[i]); caldera_gfx_fill(s, px, py + 10 * sc, 14 * sc, sc, 0x000000u);
          caldera_gfx_text(s, px + 20 * sc, py, rows[i], (unsigned)sc, 0, CAL_FUMAROLE);
          caldera_gfx_hline(s, px, py + lh + 4 * sc, w - (px - x) - 8 * sc, SEAM);
      } }
}
static void draw_field(const caldera_surface *s, int x, int y, int w, int h, int sc, int lh, int tb, const caldera_desktop_content *c) {
    (void)w;
    /* Field: a journal page, or the lines the kernel passes in */
    { int sx = x + 10 * sc, sy = y + tb + 10 * sc;
      caldera_gfx_text(s, sx, sy, "Thermal Interfaces:", (unsigned)sc, 0, CAL_FUMAROLE); sy += lh;
      caldera_gfx_text(s, sx, sy, "Designing for Depth", (unsigned)sc, 0, CAL_FUMAROLE); sy += lh * 2;
      if (c && c->lines) { for (unsigned i = 0; i < c->line_count && sy + 7 * sc < y + h - 4 * sc; ++i, sy += lh) if (c->lines[i]) caldera_gfx_text(s, sx, sy, c->lines[i], (unsigned)sc, 0, CAL_ASH); } }
}
static void draw_climate(const caldera_surface *s, int x, int y, int w, int h, int sc, int lh, int tb) {
    /* Climate: sliders */
    { int sx = x + 10 * sc, sy = y + tb + 10 * sc, sw = w - 20 * sc;
      static const char *names[] = { "Light", "Motion", "Sound" }; static const int vals[] = { 68, 42, 55 };
      for (int i = 0; i < 3 && sy + 18 * sc < y + h; ++i, sy += lh + 16 * sc) {
          caldera_gfx_text(s, sx, sy, names[i], (unsigned)sc, 0, CAL_FUMAROLE);
          caldera_gfx_fill(s, sx, sy + lh + 3 * sc, sw, 2 * sc, SEAM); caldera_gfx_fill(s, sx, sy + lh + 3 * sc, sw * vals[i] / 100, 2 * sc, CAL_EMBER);
          caldera_gfx_disc(s, sx + sw * vals[i] / 100, sy + lh + 4 * sc, 3 * sc, CAL_FUMAROLE);
      } }

}

void caldera_desktop_draw(const caldera_surface *s, const caldera_desktop_content *c) {
    if (!s || !s->px || s->width < 480 || s->height < 320) return;
    int w = (int)s->width, h = (int)s->height;
    int sc = h >= 700 ? 2 : 1, lh = 9 * sc + 3;
    caldera_gfx_wallpaper(s, 0, 0, w, h, 5u);

    /* top bar */
    int bar = 12 * sc + 14;
    caldera_gfx_blend(s, 0, 0, w, bar, 0x0A0B0Cu, 225);
    caldera_gfx_hline(s, 0, bar, w, 0x2C2420u);
    { int r = 6 * sc + 2, cx = 18 * sc, cy = bar / 2;
      caldera_gfx_ring(s, cx, cy, r - sc - 1, r, 25, 65, CAL_EMBER); caldera_gfx_ring(s, cx, cy, r - sc - 1, r, 115, 155, CAL_EMBER); caldera_gfx_ring(s, cx, cy, r - sc - 1, r, 205, 245, CAL_EMBER); caldera_gfx_ring(s, cx, cy, r - sc - 1, r, 295, 335, CAL_EMBER); }
    int x = 32 * sc;
    x = caldera_gfx_text(s, x, (bar - 7 * sc) / 2, "CALDERA", (unsigned)sc, 3 * sc, CAL_FUMAROLE) + 14 * sc;
    caldera_gfx_vline(s, x, bar / 4, bar / 2, SEAM); x += 14 * sc;
    x = caldera_gfx_text(s, x, (bar - 7 * sc) / 2, "STRATA", (unsigned)sc, 3 * sc, CAL_ASH) + 22 * sc;
    static const char *tabs[] = { "Workspace", "Projects", "Field", "Vault", "Climate" };
    for (int i = 0; i < 5; ++i) {
        int tw = caldera_gfx_text_width(tabs[i], (unsigned)sc, 0);
        if (x + tw + 8 * sc > w * 80 / 100) break;
        caldera_gfx_text(s, x, (bar - 7 * sc) / 2, tabs[i], (unsigned)sc, 0, i == 0 ? CAL_FUMAROLE : CAL_ASH);
        if (i == 0) caldera_gfx_fill(s, x - 4 * sc, bar - 2 * sc, tw + 8 * sc, 2 * sc, CAL_EMBER);
        x += tw + 16 * sc;
    }
    {   /* status cluster after the moodboard: network and sound glyphs, drawn from rings and rectangles */
        int tw0 = c && c->status ? caldera_gfx_text_width(c->status, (unsigned)sc, 1) : 0;
        int wx = w - tw0 - 14 * sc - 40 * sc, wy = bar / 2 + 4 * sc;
        for (int k = 1; k <= 3; ++k) caldera_gfx_ring(s, wx, wy, 2 * k * sc + sc, 2 * k * sc + 2 * sc, 225, 315, CAL_ASH);
        caldera_gfx_disc(s, wx, wy, sc, CAL_ASH);
        int sx = wx + 16 * sc, sy = bar / 2;
        caldera_gfx_fill(s, sx, sy - 2 * sc, 3 * sc, 4 * sc, CAL_ASH);
        for (int i = 0; i < 3 * sc; ++i) caldera_gfx_fill(s, sx + 3 * sc + i, sy - 2 * sc - i, 1, 4 * sc + 2 * i, CAL_ASH);
        caldera_gfx_ring(s, sx + 4 * sc, sy, 3 * sc, 3 * sc + sc, 135, 225, CAL_ASH);
    }
    if (c && c->status) { int tw = caldera_gfx_text_width(c->status, (unsigned)sc, 1); caldera_gfx_text(s, w - tw - 14 * sc, (bar - 7 * sc) / 2, c->status, (unsigned)sc, 1, CAL_ASH); }

    /* windows: geometry, stacking order and focus come from the window manager core (wm.c). The preview places the three windows, then plays a short
     * scripted pointer drag through the real pointer state machine (grab CLIMATE by its title bar, drag it over FIELD), so the picture shows real
     * stacking, focus and clamping. It is a preview: nothing here reacts to a real pointer yet. */
    int top = bar + h * 6 / 100, wh = h * 44 / 100, gap = w * 15 / 1000 + 4;
    int vx = w * 3 / 100, vw = w * 40 / 100, fx = vx + vw + gap, fw = w * 31 / 100, cx2 = fx + fw + gap, cw = w - cx2 - w * 3 / 100;
    int tb = 10 * sc + 10;
    static wm_t wm;
    wm_init(&wm, w, h, bar + 1, 44 * sc, tb);
    wm_add(&wm, vx, top, vw, wh, "VAULT"); wm_add(&wm, fx, top, fw, wh, "FIELD"); int climate_id = wm_add(&wm, cx2, top, cw, wh, "CLIMATE");
    wm_pointer(&wm, WM_EV_DOWN, cx2 + cw / 3, top + tb / 2);
    wm_pointer(&wm, WM_EV_MOVE, cx2 + cw / 3 - 4 * gap * sc, top + tb / 2 + wh / 6);
    wm_pointer(&wm, WM_EV_MOVE, cx2 + cw / 3 - 5 * gap * sc, top + tb / 2 + wh / 5);
    wm_pointer(&wm, WM_EV_UP, cx2 + cw / 3 - 5 * gap * sc, top + tb / 2 + wh / 5);
    for (int p = 0; p < wm.count; ++p) {                                                   /* bottom to top */
        const wm_window *ww = &wm.win[wm.order[p]];
        int is_v = ww->title[0] == 'V', is_f = ww->title[0] == 'F';
        window(s, ww->x, ww->y, ww->w, ww->h, ww->title, is_v ? ICON_VAULT : is_f ? ICON_FIELD : ICON_CLIMATE, sc, ww->id == wm.focus);
        if (is_v) draw_vault(s, ww->x, ww->y, ww->w, ww->h, sc, lh, tb);
        else if (is_f) draw_field(s, ww->x, ww->y, ww->w, ww->h, sc, lh, tb, c);
        else draw_climate(s, ww->x, ww->y, ww->w, ww->h, sc, lh, tb);
    }
    (void)climate_id;

    /* command dock */
    { int tile = 20 * sc, gp = 6 * sc, n = 7, label = caldera_gfx_text_width("COMMAND", (unsigned)sc, 2 * sc);
      int dw = label + 24 * sc + n * tile + (n - 1) * gp + 16 * sc, dh = tile + 12 * sc, dx = (w - dw) / 2, dy = h - dh - 12 * sc;
      caldera_gfx_blend(s, dx, dy, dw, dh, 0x0A0B0Cu, 230); caldera_gfx_rect(s, dx, dy, dw, dh, 1, SEAM);
      caldera_gfx_text(s, dx + 10 * sc, dy + (dh - 7 * sc) / 2, "COMMAND", (unsigned)sc, 2 * sc, CAL_ASH);
      int tx = dx + 10 * sc + label + 14 * sc; caldera_gfx_vline(s, tx - 7 * sc, dy + dh / 5, dh * 3 / 5, SEAM);
      static const icon_t order[] = { ICON_VAULT, ICON_FIELD, ICON_CUBE, ICON_IMAGE, ICON_PLAY, ICON_GEAR, ICON_CLIMATE };
      for (int i = 0; i < n; ++i, tx += tile + gp) {
          int ty = dy + 6 * sc;
          for (int r = 0; r < tile; ++r) {                                                    /* basalt tile: lit from above, dark at the bottom */
              unsigned k = (unsigned)(r * 255 / (tile - 1)), top = 0x26, bot = 0x0F;
              unsigned v = top - (top - bot) * k / 255; caldera_gfx_fill(s, tx, ty + r, tile, 1, v << 16 | (v + 1) << 8 | (v + 2));
          }
          if (i == 0) caldera_gfx_blend(s, tx, ty + tile * 2 / 3, tile, tile / 3, CAL_EMBER, 46);   /* the active tile glows from below */
          caldera_gfx_rect(s, tx, ty, tile, tile, 1, i == 0 ? 0x6A3B24u : SEAM); caldera_gfx_hline(s, tx + 1, ty + 1, tile - 2, 0x4A4E52u);
          icon(s, order[i], tx + 3 * sc, ty + 3 * sc, tile - 6 * sc, i == 0 || i == 4 ? CAL_EMBER : i == 6 ? CAL_MINERAL : CAL_FUMAROLE);
          if (i == 0) caldera_gfx_fill(s, tx + 2, dy + dh - 3 * sc, tile - 4, 2 * sc, CAL_EMBER);
      } }
}
