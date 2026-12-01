#include "libc.h"
/* mv SRC DST: renames or moves a file or directory with the rename system call (atomic for the directory entry; an existing DST file is replaced, a
 * directory is not). `mv SRC DIR` moves SRC into the directory DIR. */
int main(int argc, char **argv) {
    if (argc != 3) { eprintf("usage: mv SRC DST\n"); return 2; }
    caldera_user_stat st;
    if (sys_stat(argv[1], &st) < 0) { eprintf("mv: %s: no such file or directory\n", argv[1]); return 1; }
    char target[CALDERA_PATH_MAX];
    const char *dst = argv[2];
    caldera_user_stat dt;
    if (sys_stat(dst, &dt) == 0 && dt.is_dir) {                         /* into a directory: keep the source's base name */
        const char *base = argv[1], *q;
        for (q = argv[1]; *q; ++q) if (*q == '/' && q[1]) base = q + 1;
        size_t n = strlen(dst), m = strlen(base);
        while (m && base[m - 1] == '/') --m;
        if (n + 1 + m + 1 > sizeof target) { eprintf("mv: name too long\n"); return 1; }
        memcpy(target, dst, n); if (n && target[n - 1] != '/') target[n++] = '/';
        memcpy(target + n, base, m); target[n + m] = 0; dst = target;
    }
    int64_t r = sys_rename(argv[1], dst, CALDERA_RENAME_REPLACE);
    if (r < 0) { eprintf("mv: cannot move %s to %s (error %d)\n", argv[1], dst, (int)r); return 1; }
    return 0;
}
