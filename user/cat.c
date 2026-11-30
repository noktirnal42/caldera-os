#include "libc.h"
static int copy(int in, const char *name) {
    static char buf[4096];
    for (;;) {
        int64_t n = sys_read(in, buf, sizeof buf);
        if (n < 0) { eprintf("cat: %s: error %d\n", name, (int)n); return 1; }
        if (n == 0) return 0;
        if (write_all(1, buf, (size_t)n) != 0) return 1;
    }
}
int main(int argc, char **argv) {
    if (argc == 1) return copy(0, "stdin");
    int status = 0;
    for (int i = 1; i < argc; ++i) {
        int64_t fd = sys_open(argv[i], CALDERA_O_RDONLY);
        if (fd < 0) { eprintf("cat: %s: cannot open (error %d)\n", argv[i], (int)fd); status = 1; continue; }
        if (copy((int)fd, argv[i])) status = 1;
        sys_close(fd);
    }
    return status;
}
