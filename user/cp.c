#include "libc.h"
int main(int argc, char **argv) {
    static char buf[4096];
    if (argc != 3) { eprintf("usage: cp SRC DST\n"); return 2; }
    int64_t in = sys_open(argv[1], CALDERA_O_RDONLY);
    if (in < 0) { eprintf("cp: %s: cannot open (error %d)\n", argv[1], (int)in); return 1; }
    int64_t out = sys_open(argv[2], CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC);
    if (out < 0) { eprintf("cp: %s: cannot create (error %d)\n", argv[2], (int)out); return 1; }
    int status = 0;
    for (;;) {
        int64_t n = sys_read(in, buf, sizeof buf);
        if (n < 0) { status = 1; break; }
        if (n == 0) break;
        if (write_all((int)out, buf, (size_t)n) != 0) { eprintf("cp: write failed\n"); status = 1; break; }
    }
    sys_close(in); sys_close(out);
    return status;
}
