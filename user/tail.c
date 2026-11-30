#include "libc.h"
/* tail [-n N] [FILE...]: the last N lines (default 10). Reads at most the final 64 KiB of each input. */
static char buf[65536];
static int tail(int fd, int64_t lines) {
    size_t len = 0;
    for (;;) {
        if (len == sizeof buf) { memmove(buf, buf + 4096, len - 4096); len -= 4096; }       /* keep the newest bytes */
        int64_t n = sys_read(fd, buf + len, sizeof buf - len);
        if (n < 0) return 1;
        if (n == 0) break;
        len += (size_t)n;
    }
    size_t start = len; int64_t seen = 0;
    if (lines <= 0) return 0;
    while (start > 0) {
        if (buf[start - 1] == '\n' && start != len && ++seen == lines) break;
        --start;
    }
    return write_all(1, buf + start, len - start) ? 1 : 0;
}
int main(int argc, char **argv) {
    int64_t lines = 10; int i = 1;
    if (i + 1 < argc && !strcmp(argv[i], "-n")) { lines = atoi(argv[i + 1]); i += 2; }
    if (i >= argc) return tail(0, lines);
    int status = 0;
    for (; i < argc; ++i) {
        int64_t fd = sys_open(argv[i], CALDERA_O_RDONLY);
        if (fd < 0) { eprintf("tail: %s: cannot open (error %d)\n", argv[i], (int)fd); status = 1; continue; }
        if (tail((int)fd, lines)) status = 1;
        sys_close(fd);
    }
    return status;
}
