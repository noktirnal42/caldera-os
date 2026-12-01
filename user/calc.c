#include "libc.h"
#include "gui.h"
#include "cmodel.h"
#include "input_core.h"
/* calc: the desktop calculator. Fixed-point decimal arithmetic (6 decimal places, exact, no floating point; see user/cmodel.c), + - * / with precedence, parentheses and unary minus. Click the
 * buttons or type: digits . + - * / ( ), Enter or = to evaluate, Backspace deletes, C or Esc clears. The result stays in the line, so an operator continues from it. Every evaluation is logged
 * as "calc: EXPR = RESULT" (or "calc: EXPR -> ERROR") for the test harness. */
#define PW 252
#define PH 320
#define BX 8
#define BY 96
#define BW 56
#define BH 40
#define BGAP 6
static cm_t cm;
static uint32_t *pix;
static caldera_surface s = { 0, PW, PH, PW, 0 };
static const char *labels[5][4] = { { "C", "(", ")", "/" }, { "7", "8", "9", "*" }, { "4", "5", "6", "-" }, { "1", "2", "3", "+" }, { "0", ".", "<", "=" } };
static void draw(int pressed_r, int pressed_c) {
    s.px = pix;
    caldera_gfx_fill(&s, 0, 0, PW, PH, 0x0E1012u);
    caldera_gfx_fill(&s, 6, 6, PW - 12, 80, 0x15181Bu); caldera_gfx_rect(&s, 6, 6, PW - 12, 80, 1, 0x2C2420u);
    char shown[CM_EXPR + 2]; int n = 0; for (; cm.expr[n] && n < CM_EXPR; ++n) shown[n] = cm.expr[n]; shown[n] = 0;
    int w = caldera_gfx_text_width(shown, 1, 0);
    if (w > PW - 28) { const char *p = shown; while (caldera_gfx_text_width(p, 1, 0) > PW - 28 && *p) ++p; caldera_gfx_text(&s, 14, 18, p, 1, 0, CAL_ASH); }        /* the end of a long line stays visible */
    else caldera_gfx_text(&s, PW - 14 - w, 18, shown, 1, 0, CAL_ASH);
    const char *big = cm.err ? cm_err_text(cm.err) : cm.has_result ? cm.result : (cm.len ? "" : "0");
    if (big[0]) { int sc = caldera_gfx_text_width(big, 2, 0) <= PW - 28 ? 2 : 1; int bw = caldera_gfx_text_width(big, (unsigned)sc, 0); caldera_gfx_text(&s, PW - 14 - bw, sc == 2 ? 46 : 52, big, (unsigned)sc, 0, cm.err ? CAL_EMBER : CAL_FUMAROLE); }
    for (int r = 0; r < 5; ++r) for (int c = 0; c < 4; ++c) {
        int x = BX + c * (BW + BGAP), y = BY + r * (BH + BGAP); int op = c == 3 || (r == 0 && c < 3) || (r == 4 && c == 3), on = r == pressed_r && c == pressed_c;
        caldera_gfx_fill(&s, x, y, BW, BH, on ? 0x4A2A1Au : op ? 0x1E1A16u : 0x181B1Eu); caldera_gfx_rect(&s, x, y, BW, BH, 1, on ? CAL_EMBER : 0x2C2420u);
        int lw = caldera_gfx_text_width(labels[r][c], 2, 0); caldera_gfx_text(&s, x + (BW - lw) / 2, y + (BH - 14) / 2, labels[r][c], 2, 0, c == 3 && r == 4 ? CAL_EMBER : CAL_FUMAROLE);
    }
}
static void press(int key) {
    char before[CM_EXPR]; memcpy(before, cm.expr, (size_t)cm.len + 1);
    cm_key(&cm, key);
    if (key == '=' || key == '\n') { if (cm.err) printf("calc: %s -> %s\n", before, cm_err_text(cm.err)); else printf("calc: %s = %s\n", before, cm.result); }
}
int main(void) {
    int64_t id = sys_window(CALDERA_WIN_CREATE, PW, PH, (uint64_t)"CALC");
    if (id <= 0) { printf("calc: could not open a window (error %d)\n", (int)id); return 1; }
    int64_t m = sys_window(CALDERA_WIN_MAP, (uint64_t)id, 0, 0);
    if (m <= 0) { printf("calc: could not map the picture\n"); return 1; }
    pix = (uint32_t *)(uintptr_t)m;
    cm_init(&cm); printf("calc: window %d open\n", (int)id);
    int dirty = 1, pr = -1, pc = -1;
    for (;;) {
        caldera_win_event e; int64_t r;
        while ((r = sys_window(CALDERA_WIN_EVENT, (uint64_t)id, (uint64_t)&e, dirty ? 0 : 200)) == 1) {
            if (e.kind == CALDERA_WINEV_CLOSE) { printf("calc: close requested\n"); sys_window(CALDERA_WIN_CLOSE, (uint64_t)id, 0, 0); return 0; }
            if (e.kind == CALDERA_WINEV_DOWN && e.button_or_key == 0) {
                int c = (e.x - BX) / (BW + BGAP), rr = (e.y - BY) / (BH + BGAP);
                if (e.x >= BX && e.y >= BY && c < 4 && rr < 5 && (e.x - BX) % (BW + BGAP) < BW && (e.y - BY) % (BH + BGAP) < BH) { pr = rr; pc = c; const char *l = labels[rr][c]; press(l[0] == '<' ? 8 : l[0]); dirty = 1; }
            } else if (e.kind == CALDERA_WINEV_UP) { if (pr >= 0) { pr = pc = -1; dirty = 1; } }
            else if (e.kind == CALDERA_WINEV_KEY && !(e.mods & INPUT_MOD_CTRL)) { int k = e.button_or_key; if (k == 'x' || k == 'X') k = '*'; press(k); dirty = 1; }
        }
        if (r < 0) { printf("calc: window closed, exiting\n"); return 0; }
        if (dirty) { draw(pr, pc); sys_window(CALDERA_WIN_PRESENT, (uint64_t)id, 0, 0); dirty = 0; }
    }
}
