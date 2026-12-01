#include "termgrid.h"
static void fill(char *p, int n) { for (int i = 0; i < n; ++i) p[i] = ' '; }
void tg_init(termgrid *g) {
    unsigned char *z = (unsigned char *)g; for (unsigned i = 0; i < sizeof *g; ++i) z[i] = 0;
    for (int r = 0; r < TG_SCROLLBACK + TG_ROWS; ++r) fill(g->cell[r], TG_COLS);
    g->lines = TG_ROWS;
}
static char *live(termgrid *g, int r) { return g->cell[g->lines - TG_ROWS + r]; }
static void newline(termgrid *g) {
    if (g->row + 1 < TG_ROWS) { ++g->row; return; }
    if (g->lines < TG_SCROLLBACK + TG_ROWS) { ++g->lines; fill(g->cell[g->lines - 1], TG_COLS); }   /* the screen slides down one line of history */
    else { for (int r = 1; r < g->lines; ++r) for (int c = 0; c < TG_COLS; ++c) g->cell[r - 1][c] = g->cell[r][c]; fill(g->cell[g->lines - 1], TG_COLS); }
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static void csi_final(termgrid *g, uint8_t f) {
    int n0 = g->ncsi > 0 ? g->csi[0] : 0, n1 = g->ncsi > 1 ? g->csi[1] : 0, one = n0 ? n0 : 1;
    g->wrap_pending = 0;
    switch (f) {
    case 'H': case 'f': g->row = clampi(n0 - 1, 0, TG_ROWS - 1); g->col = clampi(n1 - 1, 0, TG_COLS - 1); break;     /* missing or 0 parameters mean 1 */
    case 'A': g->row = clampi(g->row - one, 0, TG_ROWS - 1); break;
    case 'B': g->row = clampi(g->row + one, 0, TG_ROWS - 1); break;
    case 'C': g->col = clampi(g->col + one, 0, TG_COLS - 1); break;
    case 'D': g->col = clampi(g->col - one, 0, TG_COLS - 1); break;
    case 'J':
        if (n0 == 0) { for (int c = g->col; c < TG_COLS; ++c) live(g, g->row)[c] = ' '; for (int r = g->row + 1; r < TG_ROWS; ++r) fill(live(g, r), TG_COLS); }
        else if (n0 == 1) { for (int r = 0; r < g->row; ++r) fill(live(g, r), TG_COLS); for (int c = 0; c <= g->col; ++c) live(g, g->row)[c] = ' '; }
        else if (n0 == 2) for (int r = 0; r < TG_ROWS; ++r) fill(live(g, r), TG_COLS);
        break;
    case 'K':
        if (n0 == 0) for (int c = g->col; c < TG_COLS; ++c) live(g, g->row)[c] = ' ';
        else if (n0 == 1) for (int c = 0; c <= g->col; ++c) live(g, g->row)[c] = ' ';
        else if (n0 == 2) fill(live(g, g->row), TG_COLS);
        break;
    default: break;                                                                                /* colours, modes, ...: parsed and ignored */
    }
}
void tg_put(termgrid *g, uint8_t b) {
    if (g->esc == 3) { if (b == 7) g->esc = 0; else if (b == 0x1B) g->esc = 1; return; }                  /* an operating-system command (window title ...): ignored up to BEL or ESC */
    if (g->esc == 1) { if (b == ']') { g->esc = 3; return; } if (b == '[') { g->esc = 2; g->ncsi = 0; g->csi_digits = 0; g->csi[0] = g->csi[1] = g->csi[2] = g->csi[3] = 0; } else g->esc = 0; return; }
    if (g->esc == 2) {
        if (b >= '0' && b <= '9') { if (g->ncsi < 4) { if (!g->csi_digits) { g->csi_digits = 1; g->ncsi = g->ncsi ? g->ncsi : 1; } int i = g->ncsi - 1; g->csi[i] = g->csi[i] * 10 + (b - '0'); if (g->csi[i] > 9999) g->csi[i] = 9999; } return; }
        if (b == ';') { if (!g->csi_digits && g->ncsi == 0) g->ncsi = 1; if (g->ncsi < 4) ++g->ncsi; g->csi_digits = 0; return; }
        if (b >= 0x40 && b <= 0x7E) { g->esc = 0; csi_final(g, b); return; }
        if (b >= 0x20 && b <= 0x3F) return;                                                        /* intermediate or private marker bytes (?, ...) */
        g->esc = 0; return;                                                                        /* anything else ends the sequence */
    }
    g->view = 0;                                                                                   /* output brings the live screen back */
    if (b == 0x1B) { g->esc = 1; return; }
    if (b == '\n') { g->wrap_pending = 0; newline(g); return; }
    if (b == '\r') { g->col = 0; g->wrap_pending = 0; return; }
    if (b == '\b') { if (g->col > 0) --g->col; g->wrap_pending = 0; return; }
    if (b == '\t') { g->col = (g->col / 8 + 1) * 8; if (g->col >= TG_COLS) g->col = TG_COLS - 1; g->wrap_pending = 0; return; }
    if (b < 0x20 || b > 0x7E) return;
    if (g->wrap_pending) { g->col = 0; newline(g); g->wrap_pending = 0; }
    live(g, g->row)[g->col] = (char)b;
    if (g->col + 1 < TG_COLS) ++g->col; else g->wrap_pending = 1;
}
void tg_write(termgrid *g, const void *data, unsigned n) { const uint8_t *p = data; for (unsigned i = 0; i < n; ++i) tg_put(g, p[i]); }
void tg_row(const termgrid *g, int row, char out[TG_COLS + 1]) {
    int src = clampi(g->lines - TG_ROWS - g->view + row, 0, g->lines - 1);
    for (int c = 0; c < TG_COLS; ++c) out[c] = g->cell[src][c];
    out[TG_COLS] = 0;
}
void tg_scroll_view(termgrid *g, int delta) { g->view = clampi(g->view + delta, 0, g->lines - TG_ROWS); }
int tg_cursor_visible(const termgrid *g, int *row, int *col) { if (g->view) return 0; if (row) *row = g->row; if (col) *col = g->col; return 1; }
