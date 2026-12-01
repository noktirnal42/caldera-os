#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/gui.h"
#include "../kernel/abi.h"
#include "../kernel/input_core.h"
#define W 300
#define H 200
#define GUARD 1024
static uint32_t *region; static caldera_surface surf(void) { caldera_surface s = { region + GUARD, W, H, W, 0 }; return s; }
static void guards(void) { for (int i = 0; i < GUARD; ++i) assert(region[i] == 0xDEADBEEFu && region[GUARD + W * H + i] == 0xDEADBEEFu); }
static gui_t g; static gui_action a;
static int ev(uint32_t k, int x, int y, int bk, uint32_t mods) { return gui_event(&g, k, x, y, bk, mods, &a); }
static void click(int x, int y) { ev(CALDERA_WINEV_MOVE, x, y, 0, 0); ev(CALDERA_WINEV_DOWN, x, y, 0, 0); ev(CALDERA_WINEV_UP, x, y, 0, 0); }
int main(void) {
    region = malloc((size_t)(W * H + 2 * GUARD) * 4); for (int i = 0; i < W * H + 2 * GUARD; ++i) region[i] = 0xDEADBEEFu;
    gui_init(&g); assert(g.focus == -1);
    int lab = gui_add(&g, GUI_LABEL, 10, 10, 100, 10, "A LABEL", 0), btn = gui_add(&g, GUI_BUTTON, 10, 30, 80, 24, "OK", 0), chk = gui_add(&g, GUI_CHECK, 10, 70, 120, 14, "OPTION", 0),
        sld = gui_add(&g, GUI_SLIDER, 10, 100, 216, 20, "", 30), txt = gui_add(&g, GUI_TEXT, 10, 140, 200, 24, "ab", 0);
    assert(lab == 0 && btn == 1 && chk == 2 && sld == 3 && txt == 4 && g.focus == btn && g.w[sld].value == 30 && g.w[txt].len == 2);        /* the first focusable widget has the focus */
    /* buttons: a click needs a press and a release inside; releasing elsewhere cancels */
    assert(!ev(CALDERA_WINEV_DOWN, 20, 40, 0, 0) && g.w[btn].pressed); assert(ev(CALDERA_WINEV_UP, 25, 42, 0, 0) && a.kind == GUI_ACT_CLICK && a.widget == btn && !g.w[btn].pressed);
    ev(CALDERA_WINEV_DOWN, 20, 40, 0, 0); assert(!ev(CALDERA_WINEV_UP, 200, 190, 0, 0) && !g.w[btn].pressed && a.kind == GUI_ACT_NONE);
    ev(CALDERA_WINEV_MOVE, 20, 40, 0, 0); assert(g.w[btn].hover); ev(CALDERA_WINEV_MOVE, 150, 190, 0, 0); assert(!g.w[btn].hover);
    ev(CALDERA_WINEV_DOWN, 12, 12, 0, 0); assert(!ev(CALDERA_WINEV_UP, 12, 12, 0, 0));                                                          /* labels do nothing */
    ev(CALDERA_WINEV_MOVE, 12, 12, 0, 0); assert(!g.w[lab].hover); ev(CALDERA_WINEV_MOVE, 100, 110, 0, 0); assert(!g.w[sld].hover); ev(CALDERA_WINEV_MOVE, 100, 150, 0, 0); assert(!g.w[txt].hover);      /* only buttons and check boxes light up */
    ev(CALDERA_WINEV_DOWN, 20, 40, 0, 0); assert(!ev(CALDERA_WINEV_UP, 14, 74, 0, 0) && a.kind == GUI_ACT_NONE && g.w[chk].value == 0);              /* a press that began elsewhere does not toggle the box it is released over */
    /* check boxes toggle on a click and with space; the click also focuses it */
    assert(ev(CALDERA_WINEV_DOWN, 14, 74, 0, 0) == 0 && g.focus == chk); assert(ev(CALDERA_WINEV_UP, 14, 74, 0, 0) && a.kind == GUI_ACT_TOGGLE && a.value == 1 && g.w[chk].value == 1);
    assert(ev(CALDERA_WINEV_KEY, 0, 0, ' ', 0) && a.kind == GUI_ACT_TOGGLE && a.value == 0);
    /* sliders: pressing sets the value from the pointer, dragging follows it (even outside), the ends clamp; the keys step by 5 */
    int track = 216 - 16; ev(CALDERA_WINEV_DOWN, 10 + 8 + track / 2, 108, 0, 0); assert(a.kind == GUI_ACT_SLIDE && a.value == 50 && g.capture == sld);
    assert(ev(CALDERA_WINEV_MOVE, 10 + 8 + track, 300, 0, 0) && a.value == 100); assert(ev(CALDERA_WINEV_MOVE, -500, 5, 0, 0) && a.value == 0); assert(!ev(CALDERA_WINEV_MOVE, -600, 5, 0, 0));
    ev(CALDERA_WINEV_UP, 0, 0, 0, 0); assert(g.capture == -1 && !ev(CALDERA_WINEV_MOVE, 100, 100, 0, 0));
    assert(ev(CALDERA_WINEV_KEY, 0, 0, INPUT_KEY_RIGHT, 0) && a.value == 5 && ev(CALDERA_WINEV_KEY, 0, 0, INPUT_KEY_LEFT, 0) && a.value == 0 && !ev(CALDERA_WINEV_KEY, 0, 0, INPUT_KEY_LEFT, 0));
    /* text boxes: typing, backspace, Enter, the length limit */
    click(20, 150); assert(g.focus == txt);
    assert(ev(CALDERA_WINEV_KEY, 0, 0, 'c', 0) && a.kind == GUI_ACT_TEXT && !strcmp(g.w[txt].text, "abc")); assert(ev(CALDERA_WINEV_KEY, 0, 0, 8, 0) && !strcmp(g.w[txt].text, "ab"));
    assert(ev(CALDERA_WINEV_KEY, 0, 0, '\n', 0) && a.kind == GUI_ACT_ENTER && a.widget == txt && !strcmp(g.w[txt].text, "ab"));
    for (int i = 0; i < 100; ++i) ev(CALDERA_WINEV_KEY, 0, 0, 'x', 0); assert(g.w[txt].len == GUI_TEXT_MAX - 1 && strlen(g.w[txt].text) == GUI_TEXT_MAX - 1);
    for (int i = 0; i < 100; ++i) ev(CALDERA_WINEV_KEY, 0, 0, 8, 0); assert(g.w[txt].len == 0 && !ev(CALDERA_WINEV_KEY, 0, 0, 8, 0)); assert(!ev(CALDERA_WINEV_KEY, 0, 0, 3, 0) && !ev(CALDERA_WINEV_KEY, 0, 0, 200, 0));    /* control and non-ASCII keys are ignored */
    /* Tab moves the focus through the focusable widgets (skipping the label), Shift-Tab goes back, Alt-Tab is the desktop's */
    int order[6], k = 0; g.focus = btn; for (int i = 0; i < 5; ++i) { ev(CALDERA_WINEV_KEY, 0, 0, '\t', 0); order[k++] = g.focus; } assert(order[0] == chk && order[1] == sld && order[2] == txt && order[3] == btn && order[4] == chk);
    ev(CALDERA_WINEV_KEY, 0, 0, '\t', 1); assert(g.focus == btn); ev(CALDERA_WINEV_KEY, 0, 0, '\t', 4); assert(g.focus == btn);
    assert(ev(CALDERA_WINEV_KEY, 0, 0, '\n', 0) && a.kind == GUI_ACT_CLICK && a.widget == btn);                                              /* Enter presses the focused button */
    gui_set_text(&g, lab, "NEW"); assert(!strcmp(g.w[lab].text, "NEW") && g.dirty); gui_set_text(&g, 99, "x"); gui_set_text(&g, -1, "x");
    for (int i = 0; i < GUI_MAX; ++i) gui_add(&g, GUI_LABEL, 0, 0, 1, 1, "", 0); assert(gui_add(&g, GUI_LABEL, 0, 0, 1, 1, "", 0) == -1);
    /* drawing stays inside the surface and changes pixels, whatever the rectangles */
    gui_t d; gui_init(&d); gui_add(&d, GUI_BUTTON, 5, 5, 60, 20, "BTN", 0); gui_add(&d, GUI_CHECK, 5, 40, 100, 14, "CHK", 1); gui_add(&d, GUI_SLIDER, 5, 70, 100, 20, "", 40); gui_add(&d, GUI_TEXT, 5, 100, 100, 20, "text", 0);
    caldera_surface s = surf(); caldera_gfx_fill(&s, 0, 0, W, H, 0x101010u); uint32_t before = region[GUARD + 12 * W + 12]; gui_draw(&d, &s); guards(); int changed = 0; for (int i = 0; i < W * H; ++i) changed += region[GUARD + i] != 0x101010u; assert(changed > 500); (void)before;
    gui_t e2; gui_init(&e2); gui_add(&e2, GUI_BUTTON, -50, -20, 400, 300, "EDGE", 0); gui_add(&e2, GUI_SLIDER, W - 5, H - 5, 200, 40, "", 100); gui_add(&e2, GUI_TEXT, -3, H - 3, 500, 30, "off screen", 0); gui_draw(&e2, &s); guards();
    /* fuzz: random events and widgets never break the invariants or draw outside the surface */
    srand(8);
    for (int i = 0; i < 200000; ++i) {
        gui_t f; if (i % 1000 == 0) { gui_init(&f); g = f; for (int q = 0; q < 6; ++q) gui_add(&g, (gui_kind)(rand() % 5), rand() % 200 - 20, rand() % 150 - 20, rand() % 150, rand() % 60, "w", rand() % 150 - 20); }
        ev((uint32_t)(rand() % 6), rand() % 400 - 50, rand() % 300 - 50, rand() % 300, (uint32_t)(rand() % 8));
        assert(g.focus >= -1 && g.focus < g.n && g.capture >= -1 && g.capture < g.n);
        for (int q = 0; q < g.n; ++q) { assert(g.w[q].len >= 0 && g.w[q].len < GUI_TEXT_MAX && (g.w[q].kind != GUI_SLIDER || (g.w[q].value >= 0 && g.w[q].value <= 100))); }
        if (i % 20000 == 0) { gui_draw(&g, &s); guards(); }
    }
    printf("gui toolkit test passed\n"); free(region); return 0;
}
