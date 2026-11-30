#ifndef CALDERA_GFX_WM_H
#define CALDERA_GFX_WM_H
#include <stdint.h>
/* Window-manager core for the Caldera desktop: window geometry, stacking order, focus, hit testing and the pointer state machine for moving and
 * resizing windows. Pure integer logic with no drawing and no hardware, so it is host-tested exhaustively; the compositor (not built yet) draws
 * what this decides, and an input driver (not built yet: virtio-input) will feed it events. */
#define WM_MAX_WINDOWS 16
#define WM_TITLE_MAX 24
#define WM_MIN_W 120
#define WM_MIN_H 80
#define WM_GRAB 24                 /* a window must keep at least this much of itself on screen so it can always be grabbed */
typedef struct { int id, x, y, w, h; char title[WM_TITLE_MAX]; int in_use; } wm_window;
typedef enum { WM_ZONE_NONE = 0, WM_ZONE_BODY, WM_ZONE_TITLE, WM_ZONE_CLOSE, WM_ZONE_MIN, WM_ZONE_RESIZE } wm_zone;
typedef enum { WM_EV_DOWN, WM_EV_MOVE, WM_EV_UP } wm_event_type;
typedef enum { WM_DRAG_NONE = 0, WM_DRAG_MOVE, WM_DRAG_RESIZE } wm_drag;
typedef struct {
    wm_window win[WM_MAX_WINDOWS];
    int order[WM_MAX_WINDOWS]; int count;          /* order[0] is the bottom window, order[count-1] the top; holds indexes into win[] */
    int focus;                                      /* id of the focused window, 0 if none */
    int next_id;
    int sw, sh, top, bottom;                        /* screen size and the strips (top bar, dock) windows may not cover */
    int title_h, border;
    wm_drag drag; int drag_id, grab_dx, grab_dy, start_w, start_h, start_px, start_py;
    unsigned redraws;                               /* bumped whenever something visible changed */
} wm_t;
void wm_init(wm_t *m, int screen_w, int screen_h, int top_strip, int bottom_strip, int title_h);
int wm_add(wm_t *m, int x, int y, int w, int h, const char *title);     /* id (> 0), or 0 if full; the window is placed on top and focused, clamped on screen */
int wm_remove(wm_t *m, int id);                                          /* 1 if it existed; focus moves to the new top window */
int wm_raise(wm_t *m, int id);                                           /* top of the stack and focused */
const wm_window *wm_get(const wm_t *m, int id);
/* The topmost window containing (x, y) and which part of it; WM_ZONE_NONE and id 0 over the desktop. */
int wm_hit(const wm_t *m, int x, int y, wm_zone *zone);
int wm_move_to(wm_t *m, int id, int x, int y);                           /* clamped so WM_GRAB pixels stay on screen and the window stays out of the strips */
int wm_resize_to(wm_t *m, int id, int w, int h);
int wm_pointer(wm_t *m, wm_event_type type, int x, int y);              /* returns 1 if the picture changed */
int wm_focus_next(wm_t *m);                                              /* cycle focus (like Alt-Tab): the bottom window comes to the top */
int wm_tile(wm_t *m);                                                    /* arrange all windows side by side below the top strip */
#endif
