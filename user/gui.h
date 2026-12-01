#ifndef CALDERA_USER_GUI_H
#define CALDERA_USER_GUI_H
#include <stdint.h>
#include "gfx/gfx.h"
/* A small widget toolkit for desktop programs: labels, buttons, check boxes, sliders and text boxes with the Caldera look, keyboard focus (Tab) and pointer
 * handling. It has no system calls: the program feeds it the window events it receives (caldera_win_event, kernel/abi.h), asks it to draw into the window's
 * picture, and gets back one "action" per event (a click, a toggle, a slider move, a text change, Enter in a text box). Freestanding and host-tested
 * (tests/gui_test.c). Layout is by explicit rectangles. */
#define GUI_MAX 16
#define GUI_TEXT_MAX 40
typedef enum { GUI_LABEL = 0, GUI_BUTTON, GUI_CHECK, GUI_SLIDER, GUI_TEXT } gui_kind;
typedef enum { GUI_ACT_NONE = 0, GUI_ACT_CLICK, GUI_ACT_TOGGLE, GUI_ACT_SLIDE, GUI_ACT_TEXT, GUI_ACT_ENTER } gui_action_kind;
typedef struct { gui_kind kind; int x, y, w, h; char text[GUI_TEXT_MAX]; int value; int len; int pressed, hover; } gui_widget;   /* value: check 0/1, slider 0..100 */
typedef struct { int widget; gui_action_kind kind; int value; } gui_action;
typedef struct { gui_widget w[GUI_MAX]; int n, focus, capture, dirty; } gui_t;
void gui_init(gui_t *g);
int gui_add(gui_t *g, gui_kind kind, int x, int y, int w, int h, const char *text, int value);      /* the widget's index, or -1 if full */
void gui_set_text(gui_t *g, int widget, const char *text);
/* Feed one window event (kind: CALDERA_WINEV_*). Returns 1 and fills *act if the event caused an action; sets g->dirty when anything needs redrawing. */
int gui_event(gui_t *g, uint32_t kind, int x, int y, int button_or_key, uint32_t mods, gui_action *act);
void gui_draw(const gui_t *g, const caldera_surface *s);
#endif
