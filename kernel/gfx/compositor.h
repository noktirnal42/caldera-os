#ifndef CALDERA_GFX_COMPOSITOR_H
#define CALDERA_GFX_COMPOSITOR_H
#include "gfx.h"
#include "wm.h"
#include "../input_core.h"
#include "winsrv.h"
/* The live desktop: input events (kernel/input_core.h) drive the window manager (wm.c); the scene is drawn by desktop.c. This file is pure logic plus
 * drawing into a caller-supplied surface, so it is host-tested; kernel/arch/aarch64/compositor_task.c owns the devices, the back buffer and the frame loop.
 * What it does: click a window to focus and raise it, drag a title bar to move it, drag the corner to resize it, the close box closes it, dock tiles
 * (Vault, Field, Climate) open or raise their window, Alt-Tab cycles focus, and text typed while FIELD has focus appears in it (Enter commits a line). */
#define COMP_TEXT_MAX 400
#define COMP_NOTE_MAX 96
enum { COMP_SCENE = 1, COMP_CURSOR = 2, COMP_NOTE = 4, COMP_LINE = 8 };      /* what changed: redraw the scene / move the cursor / `note` holds a log line / a line was committed */
#define COMP_CURSOR_W 12
#define COMP_CURSOR_H 19
typedef struct {
    wm_t wm; int w, h;
    int px, py;                                       /* the pointer */
    char text[COMP_TEXT_MAX]; int text_len;           /* what was typed into FIELD (lines separated by '\n') */
    char status[48];
    char note[COMP_NOTE_MAX];                         /* a one-line description of the last notable event (for the serial log), valid when COMP_NOTE was returned */
    char last_line[COMP_TEXT_MAX]; unsigned lines;    /* the last committed line and how many there have been */
    unsigned events, clicks, drags, resizes;
    winsrv *srv;                                      /* user programs' windows (optional) */
    struct { int wm_id; uint32_t cid; int nw, nh; int role; int close_pending; int pw, ph; } cl[WIN_MAX]; int ncl;                  /* nw, nh: the body size the client was last told */
    uint32_t focus_cid;                               /* the client window that was told it has the focus (0 if none) */
    uint32_t capture;                                 /* the client window that got the button press: it gets the rest of the drag */
} caldera_comp;
void caldera_comp_init(caldera_comp *c, int w, int h);
void caldera_comp_set_status(caldera_comp *c, const char *s);
void caldera_comp_set_winsrv(caldera_comp *c, winsrv *s);
/* Reconcile the window manager with the window server: new client windows appear (cascaded, focused), windows a client closed or whose process went away
 * disappear, and windows the user closed are closed in the server. Returns 1 if anything changed. Call once per frame. */
int caldera_comp_sync_clients(caldera_comp *c);
unsigned caldera_comp_handle(caldera_comp *c, const input_event *e);       /* COMP_* bit mask of what changed */
/* Draw the windows and the chrome over a surface that already holds the wallpaper. */
void caldera_comp_render(const caldera_comp *c, const caldera_surface *s);
/* The pointer arrow; its bounding box (clipped to the screen) is what has to be restored when it moves. */
void caldera_comp_draw_cursor(const caldera_comp *c, const caldera_surface *s);
void caldera_comp_cursor_rect(const caldera_comp *c, int *x, int *y, int *w, int *h);
#endif
