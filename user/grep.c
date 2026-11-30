#include "libc.h"
/* grep [-v] [-c] [-n] PATTERN [FILE...]: lines containing PATTERN as a plain substring (no regular expressions). */
static int invert, count_only, number;
static const char *pattern;

static int contains(const char *line, size_t len) {
    size_t pl = strlen(pattern);
    if (pl == 0) return 1;
    for (size_t i = 0; i + pl <= len; ++i) if (!memcmp(line + i, pattern, pl)) return 1;
    return 0;
}

/* Returns the number of selected lines, or -1 on a read error. */
static int search(int fd, const char *label, int many) {
    static char buf[4096], line[2048];
    size_t ll = 0; int selected = 0; uint64_t lineno = 0;
    for (;;) {
        int64_t n = sys_read(fd, buf, sizeof buf);
        if (n < 0) return -1;
        int eof = n == 0;
        for (int64_t i = 0; eof || i < n; ++i) {
            int end_of_line = eof ? ll > 0 : buf[i] == '\n';
            if (!eof && buf[i] != '\n') { if (ll < sizeof line - 1) line[ll++] = buf[i]; continue; }
            if (end_of_line) {
                ++lineno;
                if (contains(line, ll) != invert) {
                    ++selected;
                    if (!count_only) {
                        if (many) printf("%s:", label);
                        if (number) printf("%lu:", lineno);
                        write_all(1, line, ll); write_all(1, "\n", 1);
                    }
                }
                ll = 0;
            }
            if (eof) break;
        }
        if (eof) break;
    }
    return selected;
}

int main(int argc, char **argv) {
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; ++i) {
        for (const char *f = argv[i] + 1; *f; ++f) { if (*f == 'v') invert = 1; else if (*f == 'c') count_only = 1; else if (*f == 'n') number = 1; else { eprintf("grep: unknown option -%c\n", *f); return 2; } }
    }
    if (i >= argc) { eprintf("usage: grep [-v] [-c] [-n] PATTERN [FILE...]\n"); return 2; }
    pattern = argv[i++];
    int status = 1, many = argc - i > 1;                       /* exit 0 if anything matched, 1 if not, 2 on error */
    if (i >= argc) {
        int r = search(0, "stdin", 0);
        if (r < 0) return 2;
        if (count_only) printf("%d\n", r);
        return r > 0 ? 0 : 1;
    }
    for (; i < argc; ++i) {
        int64_t fd = sys_open(argv[i], CALDERA_O_RDONLY);
        if (fd < 0) { eprintf("grep: %s: cannot open (error %d)\n", argv[i], (int)fd); status = 2; continue; }
        int r = search((int)fd, argv[i], many);
        sys_close(fd);
        if (r < 0) { status = 2; continue; }
        if (count_only) { if (many) printf("%s:", argv[i]); printf("%d\n", r); }
        if (r > 0 && status == 1) status = 0;
    }
    return status;
}
