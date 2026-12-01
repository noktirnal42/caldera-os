#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/termgrid.h"
static termgrid g;
static char buf[TG_COLS + 1];
static const char *row(int r) { tg_row(&g, r, buf); int n = TG_COLS; while (n > 0 && buf[n - 1] == ' ') --n; buf[n] = 0; return buf; }   /* trailing spaces trimmed for comparison */
static void feed(const char *s) { tg_write(&g, s, (unsigned)strlen(s)); }
int main(void) {
    tg_init(&g);
    feed("hello\r\nworld");
    assert(!strcmp(row(0), "hello") && !strcmp(row(1), "world") && g.row == 1 && g.col == 5);
    /* carriage return and overwrite, backspace and the line discipline's "\b \b" erase */
    feed("\rWO"); assert(!strcmp(row(1), "WOrld") && g.col == 2);
    feed("\r\nabc\b \b"); assert(!strcmp(row(2), "ab") && g.col == 2);
    feed("\b\b\b\bX"); assert(!strcmp(row(2), "Xb") && g.col == 1);                   /* backspace stops at column 0 */
    /* tabs go to the next multiple of 8, the last column is the limit */
    feed("\r\n\tx\t\ty"); assert(!strcmp(row(3), "        x               y") && g.col == 25);
    feed("\r\n"); for (int i = 0; i < 20; ++i) feed("\t"); feed("z"); assert(row(4)[TG_COLS - 1] == 'z' && g.col == TG_COLS - 1 && g.wrap_pending);
    /* wrapping happens when the next printable arrives, not when the last column is filled */
    tg_init(&g); for (int i = 0; i < TG_COLS; ++i) feed("a"); assert(g.row == 0 && g.wrap_pending); feed("\r\n"); assert(g.row == 1 && g.col == 0 && !g.wrap_pending);      /* CR LF right at the margin is one line, not two (LF alone keeps the column, as on a real terminal) */
    tg_init(&g); for (int i = 0; i < TG_COLS; ++i) feed("a"); feed("b"); assert(g.row == 1 && g.col == 1 && !strcmp(row(1), "b") && strlen(row(0)) == TG_COLS);
    tg_init(&g); for (int i = 0; i < TG_COLS; ++i) feed("a"); feed("\nx"); assert(g.row == 1 && g.col == TG_COLS - 1 && g.cell[g.lines - TG_ROWS + 1][TG_COLS - 1] == 'x');     /* LF alone keeps the column and cancels a pending wrap */
    tg_init(&g); for (int i = 0; i < TG_COLS; ++i) feed("a"); feed("\rb"); assert(g.row == 0 && row(0)[0] == 'b' && row(0)[1] == 'a');                                                 /* so does CR */
    /* scrolling: the top line goes into history, the screen keeps its size */
    tg_init(&g); for (int i = 0; i < TG_ROWS + 5; ++i) { char l[16]; snprintf(l, sizeof l, "line%02d\r\n", i); feed(l); }
    assert(g.row == TG_ROWS - 1 && !strcmp(row(0), "line06") && !strcmp(row(TG_ROWS - 2), "line28") && !strcmp(row(TG_ROWS - 1), "") && g.lines == TG_ROWS + 6);
    tg_scroll_view(&g, 3); assert(!strcmp(row(0), "line03") && !strcmp(row(2), "line05") && !tg_cursor_visible(&g, 0, 0));
    tg_scroll_view(&g, 1000); assert(g.view == g.lines - TG_ROWS && !strcmp(row(0), "line00"));       /* clamped at the oldest line */
    tg_scroll_view(&g, -1000); assert(g.view == 0);
    tg_scroll_view(&g, 2); feed("\r\nmore\r\n"); assert(g.view == 0);                                  /* new output returns to the live screen */
    /* history is capped */
    tg_init(&g); for (int i = 0; i < 1000; ++i) { char l[16]; snprintf(l, sizeof l, "n%03d\r\n", i); feed(l); }
    assert(g.lines == TG_SCROLLBACK + TG_ROWS); tg_scroll_view(&g, 100000); assert(!strcmp(row(0), "n777") && g.view == TG_SCROLLBACK);        /* 1000 lines plus the empty one the cursor is on: the last 224 are kept, so the oldest is n777 */
    /* control sequences: cursor movement, erase, positioning; colours are swallowed */
    tg_init(&g); feed("\033[2J\033[Hone\033[2;3Hxy\033[1;31mred\033[0m\033[10Ainvisible?");
    assert(!strcmp(row(0), "one    invisible?") && !strcmp(row(1), "  xyred"));     /* positioning, colours swallowed, up-move clamped at the top */
    tg_init(&g); feed("abcdef\033[3D\033[1;31mXY\033[0m"); assert(!strcmp(row(0), "abcXYf"));               /* a colour change in the middle is not text */
    tg_init(&g); feed("abcdef\033[4D\033[K"); assert(!strcmp(row(0), "ab"));                               /* erase to end of line */
    tg_init(&g); feed("abcdef\033[4D\033[1K"); assert(!strcmp(row(0), "   def"));                          /* erase from start through the cursor */
    tg_init(&g); feed("abcdef\033[2K"); assert(!strcmp(row(0), ""));
    tg_init(&g); feed("one\r\ntwo\r\nthree\033[2;2H\033[J"); assert(!strcmp(row(0), "one") && !strcmp(row(1), "t") && !strcmp(row(2), ""));   /* erase below, from the cursor */
    tg_init(&g); feed("one\r\ntwo\r\nthree\033[2;2H\033[1J"); assert(!strcmp(row(0), "") && !strcmp(row(1), "  o") && !strcmp(row(2), "three"));
    tg_init(&g); feed("one\r\ntwo\033[2J"); for (int r = 0; r < TG_ROWS; ++r) assert(!strcmp(row(r), ""));
    tg_init(&g); feed("\033[5;10Hat"); assert(g.row == 4 && g.col == 11 && row(4)[9] == 'a');
    tg_init(&g); feed("\033[999;999Hq"); assert(g.row == TG_ROWS - 1 && row(TG_ROWS - 1)[TG_COLS - 1] == 'q');                              /* positions are clamped */
    tg_init(&g); feed("\033[A\033[D"); assert(g.row == 0 && g.col == 0); feed("\033[3B\033[5C"); assert(g.row == 3 && g.col == 5); feed("\033[B\033[C"); assert(g.row == 4 && g.col == 6);
    /* unknown and malformed sequences are dropped without leaking text, and do not swallow what follows */
    tg_init(&g); feed("a\033[?25lb\033[38;5;196mc\033]0;title\007d\033Me\033[mf"); assert(!strcmp(row(0), "abcdef"));                                     /* private mode, 256-colour, title (OSC) and a lone ESC M are all invisible */
    tg_init(&g); feed("a\033[?25lb"); assert(!strcmp(row(0), "ab"));
    tg_init(&g); feed("a\033[38;5;196mb"); assert(!strcmp(row(0), "ab"));
    tg_init(&g); feed("a\033]0;t\033\\b"); assert(!strcmp(row(0), "ab"));                              /* OSC ended by ESC backslash */
    tg_init(&g); feed("a\033=b"); assert(!strcmp(row(0), "ab"));                                          /* a two-byte escape */
    tg_init(&g); feed("a\033[\001b"); assert(!strcmp(row(0), "ab"));                                      /* a control byte ends a sequence */
    tg_init(&g); feed("a\x07\x80\xff\x01z"); assert(!strcmp(row(0), "az"));                              /* bell, high bytes and control characters are ignored */
    tg_init(&g); feed("\033[99999999999999999999Cx"); assert(row(0)[TG_COLS - 1] == 'x');                                      /* absurd numbers are capped, then clamped to the screen */
    /* the cursor */
    tg_init(&g); feed("hi"); { int r, c; assert(tg_cursor_visible(&g, &r, &c) && r == 0 && c == 2); }
    /* fuzz: whatever arrives, the model keeps its invariants and never writes outside */
    srand(5); tg_init(&g);
    for (long i = 0; i < 2000000; ++i) {
        int k = rand() % 12; uint8_t b = k < 6 ? (uint8_t)(32 + rand() % 95) : k == 6 ? 0x1B : k == 7 ? '[' : k == 8 ? (uint8_t)"\r\n\b\t;0123456789"[rand() % 15] : (uint8_t)rand();
        tg_put(&g, b);
        assert(g.row >= 0 && g.row < TG_ROWS && g.col >= 0 && g.col < TG_COLS && g.lines >= TG_ROWS && g.lines <= TG_SCROLLBACK + TG_ROWS && g.view >= 0 && g.view <= g.lines - TG_ROWS && g.esc >= 0 && g.esc <= 3 && g.ncsi >= 0 && g.ncsi <= 4);
        if (i % 1000 == 0) { if (rand() % 4 == 0) tg_scroll_view(&g, rand() % 50 - 25); for (int r = 0; r < TG_ROWS; ++r) { tg_row(&g, r, buf); for (int c = 0; c < TG_COLS; ++c) assert(buf[c] >= 32 && buf[c] <= 126); } }
    }
    puts("terminal grid tests passed");
    return 0;
}
