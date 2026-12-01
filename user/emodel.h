#ifndef CALDERA_EMODEL_H
#define CALDERA_EMODEL_H
#include <stdint.h>
/* The text editor's model: one flat buffer of ASCII text with '\n' line ends, a cursor, a sticky column for vertical moves, and the scroll position that keeps the cursor on screen.
 * Pure code (no system calls); user/edit.c loads and saves files and draws. Tabs are expanded to spaces when a file is loaded; anything outside printable ASCII and newline becomes '?'. */
#define EM_MAX 65536
typedef struct {
    char buf[EM_MAX]; int len, cap;           /* cap <= EM_MAX: inserts beyond it are refused (tests use a small one) */
    int cur;                                   /* cursor: byte offset, 0..len */
    int want;                                  /* the column vertical moves aim for (-1 = none: the next vertical move takes the current column) */
    int top, left;                             /* first visible line and first visible column */
    int dirty;                                 /* changed since load/save */
    int tabs_converted, replaced;              /* load statistics: tabs expanded, bytes replaced by '?' */
} em_t;
void em_init(em_t *e);
void em_load(em_t *e, const char *data, int n);                 /* replaces the text (CRLF and lone CR become LF, tabs expand to 4-column stops, other bytes become '?'; truncated at cap); cursor at 0, not dirty */
int em_insert(em_t *e, int ch);                                 /* printable ASCII or '\n' at the cursor; 1 if inserted, 0 if refused (full or not insertable) */
int em_backspace(em_t *e);                                      /* 1 if something was removed */
int em_delete(em_t *e);
void em_left(em_t *e); void em_right(em_t *e);
void em_up(em_t *e); void em_down(em_t *e);
void em_home(em_t *e); void em_end(em_t *e);                    /* start / end of the current line */
void em_page(em_t *e, int lines);                               /* move the cursor by that many lines (negative: up), clamped, keeping the sticky column */
void em_text_start(em_t *e); void em_text_end(em_t *e);
void em_set_cursor(em_t *e, int line, int col);                 /* click: clamped to the text */
int em_lines(const em_t *e);                                    /* number of lines (an empty text has one) */
int em_line_of(const em_t *e, int pos);                         /* line number of a byte offset */
int em_line_start(const em_t *e, int line);                     /* byte offset of the start of a line (clamped) */
int em_line_len(const em_t *e, int line);                       /* length of a line without its '\n' */
void em_cursor_pos(const em_t *e, int *line, int *col);
void em_scroll_to_cursor(em_t *e, int rows, int cols);          /* minimal scrolling so that the cursor is inside rows x cols */
void em_scroll(em_t *e, int delta_lines, int rows);             /* the wheel: moves the view only, clamped so the last line can reach the top */
#endif
