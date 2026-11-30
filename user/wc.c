#include "libc.h"
static int count(int fd, const char *label) {
    static char buf[2048];
    uint64_t lines = 0, words = 0, bytes = 0; int in_word = 0;
    for (;;) {
        int64_t n = sys_read(fd, buf, sizeof buf);
        if (n < 0) { eprintf("wc: read error %d\n", (int)n); return 1; }
        if (n == 0) break;
        for (int64_t i = 0; i < n; ++i) {
            char c = buf[i];
            if (c == '\n') ++lines;
            int space = c == ' ' || c == '\n' || c == '\t' || c == '\r';
            if (!space && !in_word) ++words;
            in_word = !space;
        }
        bytes += (uint64_t)n;
    }
    if (label) printf("%lu %lu %lu %s\n", lines, words, bytes, label); else printf("%lu %lu %lu\n", lines, words, bytes);
    return 0;
}
int main(int argc, char **argv) {
    if (argc == 1) return count(0, 0);
    int status = 0;
    for (int i = 1; i < argc; ++i) {
        int64_t fd = sys_open(argv[i], CALDERA_O_RDONLY);
        if (fd < 0) { eprintf("wc: %s: cannot open\n", argv[i]); status = 1; continue; }
        if (count((int)fd, argv[i])) status = 1;
        sys_close(fd);
    }
    return status;
}
