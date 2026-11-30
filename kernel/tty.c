#include "tty.h"

static void echo(caldera_tty *t, const char *s, UINT32 n) { if (t->echo) t->echo(t->echo_ctx, s, n); }

void caldera_tty_init(caldera_tty *t, caldera_tty_echo_fn echo_fn, void *ctx) {
    UINT8 *z = (UINT8 *)t;
    for (UINT64 i = 0; i < sizeof *t; ++i) z[i] = 0;
    t->echo = echo_fn; t->echo_ctx = ctx;
}

/* Move the line being typed to the queue of completed lines, or drop it whole if it does not fit (never half of a line). */
static void complete(caldera_tty *t) {
    if (t->count + t->line_len > CALDERA_TTY_QUEUE) { ++t->dropped_lines; t->line_len = 0; return; }
    for (UINT32 i = 0; i < t->line_len; ++i) t->queue[(t->head + t->count + i) % CALDERA_TTY_QUEUE] = t->line[i];
    t->count += t->line_len;
    t->line_len = 0;
    ++t->lines_completed;
}

void caldera_tty_set_intr(caldera_tty *t, void (*fn)(void *), void *ctx) { t->on_intr = fn; t->intr_ctx = ctx; }

void caldera_tty_input(caldera_tty *t, UINT8 c) {
    if (c == '\r' || c == '\n') {
        echo(t, "\r\n", 2);
        t->line[t->line_len++] = '\n';                      /* there is always room: lines stop one short of the limit */
        complete(t);
    } else if (c == 0x7F || c == 0x08) {
        if (t->line_len) { --t->line_len; echo(t, "\b \b", 3); }
    } else if (c == 0x15) {
        while (t->line_len) { --t->line_len; echo(t, "\b \b", 3); }
    } else if (c == 0x04) {
        if (t->line_len == 0) t->eof_pending = 1;
        else complete(t);                                    /* flush what was typed, without a newline */
    } else if (c == 0x03) {
        t->line_len = 0;
        echo(t, "^C\r\n", 4);
        if (t->on_intr) t->on_intr(t->intr_ctx);
    } else if (c >= 0x20 && c <= 0x7E) {
        if (t->line_len < CALDERA_TTY_LINE - 1) { t->line[t->line_len++] = c; echo(t, (const char *)&c, 1); }
        else ++t->dropped_bytes;                             /* a line that is too long stops growing; Enter still works */
    }
}

int caldera_tty_ready(const caldera_tty *t) { return t->count > 0 || t->eof_pending; }

int caldera_tty_read(caldera_tty *t, void *buf, UINT32 length) {
    if (!buf || length == 0) return -1;
    if (t->count == 0) {
        if (t->eof_pending) { t->eof_pending = 0; return 0; }
        return -1;
    }
    UINT8 *out = buf;
    UINT32 n = 0;
    while (n < length && t->count) {                         /* one line per read, like a terminal in canonical mode */
        UINT8 c = t->queue[t->head];
        t->head = (t->head + 1) % CALDERA_TTY_QUEUE; --t->count;
        out[n++] = c;
        if (c == '\n') break;
    }
    return (int)n;
}
