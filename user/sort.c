#include "libc.h"
/* sort [-r] [-n] [-u] [FILE...]: sorts lines bytewise (or numerically with -n), reversed with -r, dropping duplicates with -u.
 * Holds at most 64 KiB of text and 4096 lines. */
#define MAXL 4096
static char buf[65536 + 1];
static char *lines[MAXL];
static int reverse, numeric, uniq;
static int cmp(const char *a, const char *b) {
    int r;
    if (numeric) { int64_t x = atoi(a), y = atoi(b); r = x < y ? -1 : x > y; if (r) return reverse ? -r : r; }
    r = strcmp(a, b);
    return reverse ? -r : r;
}
int main(int argc, char **argv) {
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; ++i)
        for (const char *f = argv[i] + 1; *f; ++f) { if (*f == 'r') reverse = 1; else if (*f == 'n') numeric = 1; else if (*f == 'u') uniq = 1; else { eprintf("sort: bad option -%c\n", *f); return 2; } }
    size_t len = 0;
    int nfiles = argc - i;
    for (int k = 0; k < (nfiles ? nfiles : 1); ++k) {
        int fd = 0;
        if (nfiles) { int64_t f = sys_open(argv[i + k], CALDERA_O_RDONLY); if (f < 0) { eprintf("sort: %s: cannot open (error %d)\n", argv[i + k], (int)f); return 1; } fd = (int)f; }
        for (;;) {
            if (len >= sizeof buf - 1) { eprintf("sort: input too large\n"); return 1; }
            int64_t n = sys_read(fd, buf + len, sizeof buf - 1 - len);
            if (n < 0) return 1;
            if (n == 0) break;
            len += (size_t)n;
        }
        if (fd) sys_close(fd);
        if (len && buf[len - 1] != '\n' && len < sizeof buf - 1) buf[len++] = '\n';     /* a last line without a newline still counts */
    }
    int count = 0;
    for (size_t s = 0, e = 0; e < len; ++e) if (buf[e] == '\n') { buf[e] = 0; if (count == MAXL) { eprintf("sort: too many lines\n"); return 1; } lines[count++] = buf + s; s = e + 1; }
    for (int gap = count / 2; gap > 0; gap /= 2)                                          /* shell sort: no recursion, no allocation */
        for (int a = gap; a < count; ++a) { char *t = lines[a]; int b = a; for (; b >= gap && cmp(lines[b - gap], t) > 0; b -= gap) lines[b] = lines[b - gap]; lines[b] = t; }
    for (int a = 0; a < count; ++a) {
        if (uniq && a && !strcmp(lines[a - 1], lines[a])) continue;
        if (write_all(1, lines[a], strlen(lines[a])) || write_all(1, "\n", 1)) return 1;
    }
    return 0;
}
