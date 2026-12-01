#include "gui.h"
#include "../kernel/abi.h"
#include "../kernel/input_core.h"
static int slen(const char *s) { int n = 0; while (s && s[n]) ++n; return n; }
static void scopy(char *d, const char *s) { int i = 0; for (; s && s[i] && i < GUI_TEXT_MAX - 1; ++i) d[i] = s[i]; d[i] = 0; }
static int inside(const gui_widget *w, int x, int y) { return x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->h; }
static int focusable(const gui_widget *w) { return w->kind != GUI_LABEL; }

void gui_init(gui_t *g) { unsigned char *z = (unsigned char *)g; for (unsigned i = 0; i < sizeof *g; ++i) z[i] = 0; g->focus = -1; g->capture = -1; g->dirty = 1; }
int gui_add(gui_t *g, gui_kind kind, int x, int y, int w, int h, const char *text, int value) {
    if (g->n >= GUI_MAX) return -1;
    gui_widget *k = &g->w[g->n]; k->kind = kind; k->x = x; k->y = y; k->w = w; k->h = h; scopy(k->text, text); k->value = value; k->len = kind == GUI_TEXT ? slen(k->text) : 0;
    if (kind == GUI_SLIDER) k->value = value < 0 ? 0 : value > 100 ? 100 : value;
    if (g->focus < 0 && focusable(k)) g->focus = g->n;
    g->dirty = 1; return g->n++;
}
void gui_set_text(gui_t *g, int i, const char *t) { if (i >= 0 && i < g->n) { scopy(g->w[i].text, t); g->w[i].len = slen(g->w[i].text); g->dirty = 1; } }

static int slider_value(const gui_widget *w, int x) { int track = w->w - 16; int v = ((x - w->x - 8) * 100 + (track > 0 ? track / 2 : 0)) / (track > 0 ? track : 1); return v < 0 ? 0 : v > 100 ? 100 : v; }
static int next_focus(const gui_t *g, int from, int dir) { for (int k = 1; k <= g->n; ++k) { int i = ((from + dir * k) % g->n + g->n) % g->n; if (focusable(&g->w[i])) return i; } return from; }

int gui_event(gui_t *g, uint32_t kind, int x, int y, int bk, uint32_t mods, gui_action *act) {
    act->kind = GUI_ACT_NONE; act->widget = -1; act->value = 0;
    if (kind == CALDERA_WINEV_MOVE) {
        for (int i = 0; i < g->n; ++i) { gui_widget *w = &g->w[i]; int h = (w->kind == GUI_BUTTON || w->kind == GUI_CHECK) && inside(w, x, y); if (h != w->hover) { w->hover = h; g->dirty = 1; } }
        if (g->capture >= 0 && g->w[g->capture].kind == GUI_SLIDER) {
            gui_widget *w = &g->w[g->capture]; int v = slider_value(w, x);
            if (v != w->value) { w->value = v; g->dirty = 1; act->kind = GUI_ACT_SLIDE; act->widget = g->capture; act->value = v; return 1; }
        }
    } else if (kind == CALDERA_WINEV_DOWN) {
        for (int i = g->n - 1; i >= 0; --i) {
            gui_widget *w = &g->w[i]; if (!focusable(w) || !inside(w, x, y)) continue;
            g->focus = i; g->dirty = 1;
            if (w->kind == GUI_BUTTON) w->pressed = 1;
            else if (w->kind == GUI_SLIDER) { g->capture = i; int v = slider_value(w, x); if (v != w->value) { w->value = v; act->kind = GUI_ACT_SLIDE; act->widget = i; act->value = v; return 1; } }
            break;
        }
    } else if (kind == CALDERA_WINEV_UP) {
        g->capture = -1;
        for (int i = 0; i < g->n; ++i) {
            gui_widget *w = &g->w[i]; if (w->kind == GUI_BUTTON && w->pressed) { w->pressed = 0; g->dirty = 1; if (inside(w, x, y)) { act->kind = GUI_ACT_CLICK; act->widget = i; return 1; } }
            else if (w->kind == GUI_CHECK && inside(w, x, y) && g->focus == i) { w->value = !w->value; g->dirty = 1; act->kind = GUI_ACT_TOGGLE; act->widget = i; act->value = w->value; return 1; }
        }
    } else if (kind == CALDERA_WINEV_KEY && g->n > 0) {
        if (bk == '\t' && !(mods & 4)) { int to = g->focus < 0 ? next_focus(g, -1, 1) : next_focus(g, g->focus, (mods & 1) ? -1 : 1); if (to != g->focus) { g->focus = to; g->dirty = 1; } return 0; }
        if (g->focus < 0) return 0;
        gui_widget *w = &g->w[g->focus];
        if (w->kind == GUI_TEXT) {
            if (bk >= 32 && bk < 127 && w->len < GUI_TEXT_MAX - 1) { w->text[w->len++] = (char)bk; w->text[w->len] = 0; g->dirty = 1; act->kind = GUI_ACT_TEXT; act->widget = g->focus; return 1; }
            if (bk == 8 && w->len > 0) { w->text[--w->len] = 0; g->dirty = 1; act->kind = GUI_ACT_TEXT; act->widget = g->focus; return 1; }
            if (bk == '\n') { act->kind = GUI_ACT_ENTER; act->widget = g->focus; return 1; }
        } else if ((bk == ' ' || bk == '\n') && w->kind == GUI_BUTTON) { g->dirty = 1; act->kind = GUI_ACT_CLICK; act->widget = g->focus; return 1; }
        else if ((bk == ' ' || bk == '\n') && w->kind == GUI_CHECK) { w->value = !w->value; g->dirty = 1; act->kind = GUI_ACT_TOGGLE; act->widget = g->focus; act->value = w->value; return 1; }
        else if (w->kind == GUI_SLIDER && (bk == INPUT_KEY_LEFT || bk == INPUT_KEY_RIGHT)) { int v = w->value + (bk == INPUT_KEY_RIGHT ? 5 : -5); v = v < 0 ? 0 : v > 100 ? 100 : v; if (v != w->value) { w->value = v; g->dirty = 1; act->kind = GUI_ACT_SLIDE; act->widget = g->focus; act->value = v; return 1; } }
    }
    return 0;
}

void gui_draw(const gui_t *g, const caldera_surface *s) {
    for (int i = 0; i < g->n; ++i) {
        const gui_widget *w = &g->w[i]; int foc = i == g->focus;
        switch (w->kind) {
        case GUI_LABEL: caldera_gfx_text(s, w->x, w->y, w->text, 1, 1, CAL_FUMAROLE); break;
        case GUI_BUTTON:
            caldera_gfx_fill(s, w->x, w->y, w->w, w->h, w->pressed ? 0xB84A1Au : w->hover ? 0x3A3F42u : 0x25292Bu);
            caldera_gfx_rect(s, w->x, w->y, w->w, w->h, 1, foc ? CAL_MAGMA : CAL_EMBER);
            caldera_gfx_text(s, w->x + (w->w - caldera_gfx_text_width(w->text, 1, 2)) / 2, w->y + (w->h - 7) / 2, w->text, 1, 2, CAL_FUMAROLE); break;
        case GUI_CHECK:
            caldera_gfx_fill(s, w->x, w->y, 14, 14, 0x16191Bu); caldera_gfx_rect(s, w->x, w->y, 14, 14, 1, foc ? CAL_MAGMA : w->hover ? CAL_FUMAROLE : CAL_ASH);
            if (w->value) caldera_gfx_fill(s, w->x + 3, w->y + 3, 8, 8, CAL_EMBER);
            caldera_gfx_text(s, w->x + 22, w->y + 4, w->text, 1, 1, CAL_FUMAROLE); break;
        case GUI_SLIDER: {
            int ty = w->y + w->h / 2, track = w->w - 16; caldera_gfx_fill(s, w->x + 8, ty - 1, track, 3, 0x3A3F42u); caldera_gfx_fill(s, w->x + 8, ty - 1, track * w->value / 100, 3, CAL_EMBER);
            caldera_gfx_disc(s, w->x + 8 + track * w->value / 100, ty, 6, foc ? CAL_MAGMA : CAL_FUMAROLE); break; }
        case GUI_TEXT: {
            caldera_gfx_fill(s, w->x, w->y, w->w, w->h, 0x16191Bu); caldera_gfx_rect(s, w->x, w->y, w->w, w->h, 1, foc ? CAL_EMBER : 0x3A3F42u);
            int tx = caldera_gfx_text(s, w->x + 6, w->y + (w->h - 7) / 2, w->text, 1, 0, CAL_FUMAROLE); if (foc) caldera_gfx_fill(s, tx + 1, w->y + 4, 5, w->h - 8, CAL_EMBER); break; }
        }
    }
}
