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

/* Blend black over the rectangle (rx, ry, rw, rh) except where it lies inside the window body (bx, by, bw, bh): the body is drawn over the shadow
 * anyway, so skipping it makes shadows cost a perimeter instead of an area (this is what lets windows be dragged smoothly). */
static void blend_around(const caldera_surface *s, int rx, int ry, int rw, int rh, int bx, int by, int bw, int bh, unsigned a) {
    int r1 = rx + rw, b1 = ry + rh, bx1 = bx + bw, by1 = by + bh;
    int mid0 = ry > by ? ry : by, mid1 = b1 < by1 ? b1 : by1;
    if (ry < by) caldera_gfx_blend(s, rx, ry, rw, (by < b1 ? by : b1) - ry, 0x000000u, a);                        /* above the body */
    if (b1 > by1) { int t = ry > by1 ? ry : by1; caldera_gfx_blend(s, rx, t, rw, b1 - t, 0x000000u, a); }          /* below it */
    if (mid1 > mid0) {
        if (rx < bx) caldera_gfx_blend(s, rx, mid0, (bx < r1 ? bx : r1) - rx, mid1 - mid0, 0x000000u, a);          /* left of it */
        if (r1 > bx1) { int t = rx > bx1 ? rx : bx1; caldera_gfx_blend(s, t, mid0, r1 - t, mid1 - mid0, 0x000000u, a); }
    }
}

static void window(const caldera_surface *s, int x, int y, int w, int h, const char *title, icon_t k, int sc, int focused) {
    /* a soft shadow: stacked translucent black rings that fall off with distance, offset downward as if the light were above */
    for (int i = 14; i >= 1; i -= 1) {
        int a = 3 + (14 - i) / 2;
        blend_around(s, x - i, y - i + 8, w + 2 * i, h + 2 * i, x, y, w, h, (unsigned)a);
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
static void draw_field(const caldera_surface *s, int x, int y, int w, int h, int sc, int lh, int tb, const caldera_desktop_content *c, int focused) {
    /* Field: a journal page, the lines the kernel passes in, and (live desktop) the text typed into it */
    { int sx = x + 10 * sc, sy = y + tb + 10 * sc;
      caldera_gfx_text(s, sx, sy, "Thermal Interfaces:", (unsigned)sc, 0, CAL_FUMAROLE); sy += lh;
      caldera_gfx_text(s, sx, sy, "Designing for Depth", (unsigned)sc, 0, CAL_FUMAROLE); sy += lh * 2;
      if (c && c->lines) { for (unsigned i = 0; i < c->line_count && sy + 7 * sc < y + h - 4 * sc; ++i, sy += lh) if (c->lines[i]) caldera_gfx_text(s, sx, sy, c->lines[i], (unsigned)sc, 0, CAL_ASH); }
      if (c && c->typed) {
          int per = (w - 20 * sc) / (6 * sc); if (per < 4) per = 4; if (per > 120) per = 120;
          sy += lh / 2; caldera_gfx_hline(s, x + 8 * sc, sy - 3 * sc, w - 16 * sc, SEAM);
          char buf[124]; int n = 0, line_y = sy, last_x = sx, last_y = sy;
          for (const char *p = c->typed;;) {
              char ch = *p;
              if (ch && ch != '\n') { buf[n++] = ch; ++p; if (n < per) continue; }                      /* wrap when the line is full */
              else if (ch) ++p;                                                                        /* a newline ends the line */
              buf[n] = 0;
              if (line_y + 7 * sc >= y + h - 2 * sc) break;
              last_x = caldera_gfx_text(s, sx, line_y, buf, (unsigned)sc, 0, CAL_FUMAROLE); last_y = line_y;
              if (ch == 0) break;
              n = 0; line_y += lh; last_x = sx; last_y = line_y;
          }
          if (focused) caldera_gfx_fill(s, last_x + sc, last_y, 5 * sc, 8 * sc, CAL_EMBER);                  /* the caret */
      } }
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

/* ---- layout shared by the preview, the live compositor and hit testing ---- */
typedef struct { int sc, lh, bar, tb, top, wh, strip, vx, vw, fx, fw, cx, cw; } geom_t;
static geom_t geometry(int w, int h) {
    geom_t g; g.sc = h >= 700 ? 2 : 1; g.lh = 9 * g.sc + 3; g.bar = 12 * g.sc + 14;
    g.top = g.bar + h * 6 / 100; g.wh = h * 44 / 100; int gap = w * 15 / 1000 + 4;
    g.vx = w * 3 / 100; g.vw = w * 40 / 100; g.fx = g.vx + g.vw + gap; g.fw = w * 31 / 100; g.cx = g.fx + g.fw + gap; g.cw = w - g.cx - w * 3 / 100;
    g.tb = 10 * g.sc + 10; g.strip = 44 * g.sc;
    return g;
}
typedef struct { int dx, dy, dw, dh, tile, gp, n, label, tx0; } dock_t;
static dock_t dock_geometry(int w, int h, int sc) {
    dock_t d; d.tile = 20 * sc; d.gp = 6 * sc; d.n = 7; d.label = caldera_gfx_text_width("COMMAND", (unsigned)sc, 2 * sc);
    d.dw = d.label + 24 * sc + d.n * d.tile + (d.n - 1) * d.gp + 16 * sc; d.dh = d.tile + 12 * sc; d.dx = (w - d.dw) / 2; d.dy = h - d.dh - 12 * sc;
    d.tx0 = d.dx + 10 * sc + d.label + 14 * sc;
    return d;
}

void caldera_desktop_layout(wm_t *wm, int w, int h) {
    geom_t g = geometry(w, h);
    wm_init(wm, w, h, g.bar + 1, g.strip, g.tb);
    wm_add(wm, g.vx, g.top, g.vw, g.wh, "VAULT"); wm_add(wm, g.fx, g.top, g.fw, g.wh, "FIELD"); wm_add(wm, g.cx, g.top, g.cw, g.wh, "CLIMATE");
}
void caldera_desktop_default_rect(int w, int h, const char *title, int *x, int *y, int *ww, int *hh) {
    geom_t g = geometry(w, h); char t = title ? title[0] : 'V';
    *y = g.top; *hh = g.wh;
    if (t == 'F') { *x = g.fx; *ww = g.fw; } else if (t == 'C') { *x = g.cx; *ww = g.cw; } else { *x = g.vx; *ww = g.vw; }
}
int caldera_desktop_dock_hit(int w, int h, int x, int y) {
    geom_t g = geometry(w, h); dock_t d = dock_geometry(w, h, g.sc);
    if (y < d.dy || y >= d.dy + d.dh) return -1;
    for (int i = 0; i < d.n; ++i) { int tx = d.tx0 + i * (d.tile + d.gp); if (x >= tx && x < tx + d.tile && y >= d.dy + 6 * g.sc && y < d.dy + 6 * g.sc + d.tile) return i; }
    return -1;
}
void caldera_desktop_wallpaper(const caldera_surface *s) { if (s && s->px) caldera_gfx_wallpaper(s, 0, 0, (int)s->width, (int)s->height, 5u); }

void caldera_desktop_windows(const caldera_surface *s, const wm_t *wm, const caldera_desktop_content *c) {
    if (!s || !s->px || s->width < 480 || s->height < 320) return;
    geom_t g = geometry((int)s->width, (int)s->height);
    for (int p = 0; p < wm->count; ++p) {                                                  /* bottom to top */
        const wm_window *ww = &wm->win[wm->order[p]];
        int is_v = ww->title[0] == 'V', is_f = ww->title[0] == 'F', foc = ww->id == wm->focus;
        if (ww->role == WM_ROLE_BAR || ww->role == WM_ROLE_DOCK || ww->role == WM_ROLE_POPUP) {               /* chromeless: the program's picture is the whole window */
            if (c && c->client_draw) c->client_draw(c->client_ctx, ww->id, s, ww->x, ww->y, ww->w, ww->h);
            continue;
        }
        window(s, ww->x, ww->y, ww->w, ww->h, ww->title, is_v ? ICON_VAULT : is_f ? ICON_FIELD : ICON_CLIMATE, g.sc, foc);
        if (c && c->client_draw && c->client_draw(c->client_ctx, ww->id, s, ww->x + 1, ww->y + g.tb + 1, ww->w - 2, ww->h - g.tb - 2)) continue;
        if (is_v) draw_vault(s, ww->x, ww->y, ww->w, ww->h, g.sc, g.lh, g.tb);
        else if (is_f) draw_field(s, ww->x, ww->y, ww->w, ww->h, g.sc, g.lh, g.tb, c, foc);
        else draw_climate(s, ww->x, ww->y, ww->w, ww->h, g.sc, g.lh, g.tb);
    }
}

void caldera_desktop_chrome(const caldera_surface *s, const caldera_desktop_content *c) {
    if (!s || !s->px || s->width < 480 || s->height < 320) return;
    int w = (int)s->width, h = (int)s->height;
    geom_t g = geometry(w, h); int sc = g.sc, bar = g.bar;
    /* top bar (a program with the BAR role replaces it) */
    if (!(c && c->has_bar)) {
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
    }

    /* command dock (a program with the DOCK role replaces it) */
    if (!(c && c->has_dock)) { dock_t d = dock_geometry(w, h, sc); int tile = d.tile, dx = d.dx, dy = d.dy, dw = d.dw, dh = d.dh;
      caldera_gfx_blend(s, dx, dy, dw, dh, 0x0A0B0Cu, 230); caldera_gfx_rect(s, dx, dy, dw, dh, 1, SEAM);
      caldera_gfx_text(s, dx + 10 * sc, dy + (dh - 7 * sc) / 2, "COMMAND", (unsigned)sc, 2 * sc, CAL_ASH);
      int tx = d.tx0; caldera_gfx_vline(s, tx - 7 * sc, dy + dh / 5, dh * 3 / 5, SEAM);
      static const icon_t order[] = { ICON_VAULT, ICON_FIELD, ICON_CUBE, ICON_IMAGE, ICON_PLAY, ICON_GEAR, ICON_CLIMATE };
      for (int i = 0; i < d.n; ++i, tx += tile + d.gp) {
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

void caldera_desktop_draw(const caldera_surface *s, const caldera_desktop_content *c) {
    if (!s || !s->px || s->width < 480 || s->height < 320) return;
    int w = (int)s->width, h = (int)s->height;
    geom_t g = geometry(w, h);
    caldera_desktop_wallpaper(s);
    /* windows: geometry, stacking order and focus come from the window manager core (wm.c). The preview places the three windows, then plays a short
     * scripted pointer drag through the real pointer state machine (grab CLIMATE by its title bar, drag it over FIELD), so the picture shows real
     * stacking, focus and clamping. The live desktop (compositor.c) drives the same functions from real input. */
    static wm_t wm;
    caldera_desktop_layout(&wm, w, h);
    int gap = w * 15 / 1000 + 4, cx2 = g.cx, cw = g.cw, top = g.top, tb = g.tb, wh = g.wh, sc = g.sc;
    wm_pointer(&wm, WM_EV_DOWN, cx2 + cw / 3, top + tb / 2);
    wm_pointer(&wm, WM_EV_MOVE, cx2 + cw / 3 - 4 * gap * sc, top + tb / 2 + wh / 6);
    wm_pointer(&wm, WM_EV_MOVE, cx2 + cw / 3 - 5 * gap * sc, top + tb / 2 + wh / 5);
    wm_pointer(&wm, WM_EV_UP, cx2 + cw / 3 - 5 * gap * sc, top + tb / 2 + wh / 5);
    caldera_desktop_windows(s, &wm, c);
    caldera_desktop_chrome(s, c);
}
