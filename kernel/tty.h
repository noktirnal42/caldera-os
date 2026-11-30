#ifndef CALDERA_TTY_H
#define CALDERA_TTY_H
#include "../bootloader/uefi.h"

/* Console line discipline (canonical mode), independent of the hardware. Bytes arrive one at a time from the UART interrupt;
 * the discipline edits the line being typed, echoes through a callback, and hands completed lines to readers.
 *   Enter (CR or LF)  completes the line (echoed as CR LF; a read returns the line including its '\\n')
 *   Backspace / DEL   erases the last character of the line being typed
 *   Ctrl-U            erases the whole line being typed
 *   Ctrl-D            on an empty line: end-of-file (one read returns 0); otherwise completes the line without a newline
 *   Ctrl-C            abandons the line being typed and calls on_intr if set (a pty turns that into an interrupt of its foreground process)
 * Only printable ASCII is accepted into a line; everything else is ignored. Not thread-safe: the interrupt handler and readers
 * must not run concurrently (the kernel masks interrupts around reads). */
#define CALDERA_TTY_LINE 256u        /* longest line being typed, including the newline */
#define CALDERA_TTY_QUEUE 1024u      /* completed lines waiting for a reader */
typedef void (*caldera_tty_echo_fn)(void *ctx, const char *text, UINT32 length);
typedef struct {
    UINT8 line[CALDERA_TTY_LINE]; UINT32 line_len;
    UINT8 queue[CALDERA_TTY_QUEUE]; UINT32 head, count;
    int eof_pending;
    caldera_tty_echo_fn echo; void *echo_ctx;
    void (*on_intr)(void *ctx); void *intr_ctx;   /* Ctrl-C: called after the line is abandoned (a pty uses it to interrupt its foreground process) */
    UINT64 dropped_lines, dropped_bytes, lines_completed;
} caldera_tty;

void caldera_tty_init(caldera_tty *t, caldera_tty_echo_fn echo, void *ctx);
void caldera_tty_set_intr(caldera_tty *t, void (*fn)(void *), void *ctx);
void caldera_tty_input(caldera_tty *t, UINT8 byte);
/* The next completed line (at most `length` bytes of it; a longer line is returned over several reads). Returns the byte count,
 * 0 for end-of-file (reported once per Ctrl-D), or -1 if nothing is ready yet (the caller should wait and retry). */
int caldera_tty_read(caldera_tty *t, void *buf, UINT32 length);
int caldera_tty_ready(const caldera_tty *t);              /* would a read return something now? */
#endif
