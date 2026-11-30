#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/tty.h"

static char echoed[4096]; static UINT32 echoed_len;
static void echo_fn(void *c, const char *s, UINT32 n) { (void)c; assert(echoed_len + n < sizeof echoed); memcpy(echoed + echoed_len, s, n); echoed_len += n; echoed[echoed_len] = 0; }
static caldera_tty t;
static void fresh(void) { caldera_tty_init(&t, echo_fn, 0); echoed_len = 0; echoed[0] = 0; }
static void type(const char *s) { for (; *s; ++s) caldera_tty_input(&t, (UINT8)*s); }
static int rd(char *buf, UINT32 n) { return caldera_tty_read(&t, buf, n); }

int main(void) {
    char b[600];
    /* a line is not readable until Enter, and it is echoed as it is typed */
    fresh();
    assert(rd(b, 10) == -1 && !caldera_tty_ready(&t));
    type("echo hi");
    assert(rd(b, 10) == -1 && !strcmp(echoed, "echo hi"));
    type("\r");
    assert(caldera_tty_ready(&t) && !strcmp(echoed, "echo hi\r\n"));                    /* Enter echoes CR LF */
    assert(rd(b, 100) == 8 && !memcmp(b, "echo hi\n", 8) && rd(b, 10) == -1);           /* the terminator is a plain '\n' */
    type("a\nb\r\n");                                                                    /* LF and CR both end a line; CR LF is two empty-ish lines */
    assert(rd(b, 100) == 2 && !memcmp(b, "a\n", 2) && rd(b, 100) == 2 && !memcmp(b, "b\n", 2) && rd(b, 100) == 1 && b[0] == '\n');
    /* one line per read, however much is queued; a short buffer gets the line in pieces */
    fresh(); type("first\rsecond\rthird\r");
    assert(rd(b, 100) == 6 && !memcmp(b, "first\n", 6) && rd(b, 3) == 3 && !memcmp(b, "sec", 3) && rd(b, 100) == 4 && !memcmp(b, "ond\n", 4) && rd(b, 100) == 6);
    assert(rd(b, 100) == -1);
    /* backspace (both codes), erase-line, and nothing to erase */
    fresh(); type("abcd"); caldera_tty_input(&t, 0x7F); caldera_tty_input(&t, 0x08); type("X\r");
    assert(rd(b, 100) == 4 && !memcmp(b, "abX\n", 4));
    assert(!strcmp(echoed, "abcd\b \b\b \bX\r\n"));                                      /* the screen is told to wipe each character */
    fresh(); caldera_tty_input(&t, 0x7F); caldera_tty_input(&t, 0x08); assert(echoed_len == 0);   /* backspace on an empty line does nothing */
    type("wrong"); caldera_tty_input(&t, 0x15); type("right\r");
    assert(rd(b, 100) == 6 && !memcmp(b, "right\n", 6));
    assert(strstr(echoed, "\b \b\b \b\b \b\b \b\b \bright\r\n"));                          /* five characters wiped */
    /* Ctrl-C abandons the line; Ctrl-D ends the file on an empty line, or flushes a partial one */
    fresh(); type("never"); caldera_tty_input(&t, 0x03); type("ok\r");
    assert(rd(b, 100) == 3 && !memcmp(b, "ok\n", 3) && strstr(echoed, "^C\r\n"));
    fresh(); caldera_tty_input(&t, 0x04);
    assert(caldera_tty_ready(&t) && rd(b, 100) == 0 && !caldera_tty_ready(&t) && rd(b, 100) == -1);   /* end of file, reported once */
    type("x"); caldera_tty_input(&t, 0x04); assert(rd(b, 100) == 1 && b[0] == 'x');                  /* partial line flushed, no newline */
    caldera_tty_input(&t, 0x04); caldera_tty_input(&t, 0x04);                                         /* two Ctrl-D on an empty line */
    assert(rd(b, 100) == 0 && rd(b, 100) == -1);                                                        /* is still just one end-of-file, not a stream of them */
    /* non-printable input is ignored and never reaches a line */
    fresh(); caldera_tty_input(&t, 0x01); caldera_tty_input(&t, 0x1B); caldera_tty_input(&t, 0x80); caldera_tty_input(&t, 0xFF); caldera_tty_input(&t, '\t'); type("z\r");
    assert(rd(b, 100) == 2 && !memcmp(b, "z\n", 2) && !strcmp(echoed, "z\r\n"));
    /* a line longer than the limit stops growing but still ends cleanly with Enter */
    fresh();
    for (int i = 0; i < 1000; ++i) caldera_tty_input(&t, 'a');
    caldera_tty_input(&t, '\r');
    int n = rd(b, 600);
    assert(n == (int)CALDERA_TTY_LINE && b[n - 1] == '\n' && t.dropped_bytes == 1000 - (CALDERA_TTY_LINE - 1));
    /* a full queue drops whole lines, never half of one, and recovers when a reader catches up */
    fresh();
    for (int i = 0; i < 300; ++i) { type("0123456789"); caldera_tty_input(&t, '\r'); }       /* 300 lines of 11 bytes: more than the queue holds */
    assert(t.dropped_lines > 0 && t.count <= CALDERA_TTY_QUEUE);
    int total = 0, lines = 0;
    while ((n = rd(b, 100)) > 0) { assert(n == 11 && !memcmp(b, "0123456789\n", 11)); total += n; ++lines; }      /* every surviving line is whole */
    assert(total == lines * 11 && lines + (int)t.dropped_lines == 300);
    type("after\r"); assert(rd(b, 100) == 6 && !memcmp(b, "after\n", 6));
    /* argument handling */
    assert(rd(0, 10) == -1 && rd(b, 0) == -1);
    caldera_tty quiet; caldera_tty_init(&quiet, 0, 0); for (const char *s = "silent\r"; *s; ++s) caldera_tty_input(&quiet, (UINT8)*s);   /* no echo callback is fine */
    assert(caldera_tty_read(&quiet, b, 20) == 7);
    /* property: any byte stream is survivable; reads always return whole data and the counters stay consistent */
    srand(42);
    fresh();
    UINT32 queued_total = 0;
    for (int iter = 0; iter < 400000; ++iter) {
        caldera_tty_input(&t, (UINT8)(rand() % 3 == 0 ? "\r\x7f\x15\x04\x03\n"[rand() % 6] : rand()));
        assert(t.line_len < CALDERA_TTY_LINE && t.count <= CALDERA_TTY_QUEUE && t.head < CALDERA_TTY_QUEUE);
        if (iter % 7 == 0) { int r = rd(b, (UINT32)(1 + rand() % 300)); if (r > 0) queued_total += (UINT32)r; assert(r >= -1 && r <= 300); }
        echoed_len = 0;
    }
    (void)queued_total;
    puts("tty line discipline tests passed");
    return 0;
}
