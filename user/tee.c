#include "libc.h"
/* tee FILE...: copies standard input to standard output and to each file. */
int main(int argc, char **argv) {
    int fds[8], nf = 0;
    for (int i = 1; i < argc && nf < 8; ++i) { int64_t f = sys_open(argv[i], CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC); if (f < 0) { eprintf("tee: %s: cannot create\n", argv[i]); return 1; } fds[nf++] = (int)f; }
    static char buf[2048];
    for (;;) {
        int64_t n = sys_read(0, buf, sizeof buf);
        if (n < 0) return 1;
        if (n == 0) break;
        if (write_all(1, buf, (size_t)n)) return 1;
        for (int k = 0; k < nf; ++k) if (write_all(fds[k], buf, (size_t)n)) return 1;
    }
    for (int k = 0; k < nf; ++k) sys_close(fds[k]);
    return 0;
}
