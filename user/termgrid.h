#ifndef CALDERA_TERMGRID_H
#define CALDERA_TERMGRID_H
#include <stdint.h>
/* The text model of a terminal window: a grid of characters with a cursor, scrollback, and a small, forgiving subset of terminal control (what the shell and the utilities emit).
 * Pure integer code with no I/O, so it is host-tested; user/term.c draws it and feeds it a pty. Supported: printable ASCII; \n (next line, scrolls at the bottom), \r, \b (cursor
 * left, no erase: the line discipline sends "\b \b"), \t (next multiple of 8), BEL ignored; CSI sequences ESC [ ... : H/f (cursor position), A B C D (cursor moves), J (erase
 * display, 0/1/2), K (erase line, 0/1/2), anything else is parsed and ignored (so colour codes never show up as text); OSC sequences (ESC ] ... BEL) are skipped; other ESC sequences are dropped (two bytes). Bytes >= 0x80 and control
 * characters not listed are ignored. Lines that scroll off the top are kept (TG_SCROLLBACK of them) and can be viewed with tg_scroll_view. */
#define TG_COLS 80
#define TG_ROWS 24
#define TG_SCROLLBACK 200
typedef struct {
    char cell[TG_SCROLLBACK + TG_ROWS][TG_COLS];     /* [0 .. TG_SCROLLBACK) history, oldest first once full; the live screen is the last TG_ROWS lines */
    int lines;                                       /* lines in use: TG_ROWS at first, up to TG_SCROLLBACK + TG_ROWS */
    int row, col;                                    /* the cursor within the live screen */
    int view;                                        /* how many lines the view is scrolled back from the live screen (0 = live) */
    int wrap_pending;                                /* the cursor is past the last column: the next printable wraps first */
    int esc;                                         /* 0 none, 1 after ESC, 2 inside CSI, 3 inside OSC */
    int csi[4], ncsi, csi_digits;
} termgrid;
void tg_init(termgrid *g);
void tg_put(termgrid *g, uint8_t byte);
void tg_write(termgrid *g, const void *data, unsigned n);
/* One displayed row (0 = top of the window) with the current scroll-back view applied, NUL-terminated, trailing spaces kept (TG_COLS characters). */
void tg_row(const termgrid *g, int row, char out[TG_COLS + 1]);
void tg_scroll_view(termgrid *g, int delta_lines);   /* positive: look further back; clamped to the history */
int tg_cursor_visible(const termgrid *g, int *row, int *col);   /* 1 and where, if the live screen is shown */
#endif
