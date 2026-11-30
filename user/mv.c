#include "libc.h"
/* mv SRC DST: copies a file then removes the source (the filesystem has no rename yet, so this is not atomic). Directories are refused. */
int main(int argc, char **argv) {
    static char buf[4096];
    if (argc != 3) { eprintf("usage: mv SRC DST\n"); return 2; }
    caldera_user_stat st;
    if (sys_stat(argv[1], &st) < 0) { eprintf("mv: %s: no such file\n", argv[1]); return 1; }
    if (st.is_dir) { eprintf("mv: %s: directories are not supported\n", argv[1]); return 1; }
    if (!strcmp(argv[1], argv[2])) return 0;
    int64_t in = sys_open(argv[1], CALDERA_O_RDONLY);
    if (in < 0) { eprintf("mv: %s: cannot open\n", argv[1]); return 1; }
    int64_t out = sys_open(argv[2], CALDERA_O_WRONLY | CALDERA_O_CREAT | CALDERA_O_TRUNC);
    if (out < 0) { eprintf("mv: %s: cannot create (error %d)\n", argv[2], (int)out); return 1; }
    for (;;) {
        int64_t n = sys_read(in, buf, sizeof buf);
        if (n < 0 || (n > 0 && write_all((int)out, buf, (size_t)n))) { eprintf("mv: copy failed, source kept\n"); return 1; }
        if (n == 0) break;
    }
    sys_close(in); sys_close(out);
    if (sys_unlink(argv[1]) < 0) { eprintf("mv: copied but could not remove %s\n", argv[1]); return 1; }
    return 0;
}
