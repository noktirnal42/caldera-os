#include "libc.h"
/* head [-n N] [FILE...]: the first N lines (default 10) of each file, or of standard input. */
static int head(int fd, int64_t lines) {
    static char buf[2048];
    while (lines > 0) {
        int64_t n = sys_read(fd, buf, sizeof buf);
        if (n < 0) return 1;
        if (n == 0) break;
        int64_t cut = n;
        for (int64_t i = 0; i < n; ++i) if (buf[i] == '\n' && --lines == 0) { cut = i + 1; break; }
        if (write_all(1, buf, (size_t)cut) != 0) return 1;
    }
    return 0;
}
int main(int argc, char **argv) {
    int64_t lines = 10; int i = 1;
    if (i + 1 < argc && !strcmp(argv[i], "-n")) { lines = atoi(argv[i + 1]); i += 2; }
    if (i >= argc) return head(0, lines);
    int status = 0;
    for (; i < argc; ++i) {
        int64_t fd = sys_open(argv[i], CALDERA_O_RDONLY);
        if (fd < 0) { eprintf("head: %s: cannot open (error %d)\n", argv[i], (int)fd); status = 1; continue; }
        if (argc - i > 1 || i > 1) printf("==> %s <==\n", argv[i]);
        if (head((int)fd, lines)) status = 1;
        sys_close(fd);
    }
    return status;
}
