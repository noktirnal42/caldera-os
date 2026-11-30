#include "libc.h"
/* find [PATH] [-name GLOB] [-type f|d]: prints PATH and everything below it. GLOB supports * and ? (case-insensitive: FAT names are). Depth limited to 8. */
static const char *pat; static int want_type;                 /* 0 any, 'f', 'd' */
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int glob(const char *p, const char *s) {
    for (; *p; ++p, ++s) {
        if (*p == '*') { while (p[1] == '*') ++p; for (;; ++s) { if (glob(p + 1, s)) return 1; if (!*s) return 0; } }
        if (!*s || (*p != '?' && lower(*p) != lower(*s))) return 0;
    }
    return !*s;
}
static const char *base(const char *p) { const char *b = p; for (; *p; ++p) if (*p == '/' && p[1]) b = p + 1; return b; }
static void show(const char *path, int is_dir) {
    if (want_type == 'f' && is_dir) return;
    if (want_type == 'd' && !is_dir) return;
    if (pat && !glob(pat, base(path))) return;
    printf("%s\n", path);
}
static int walk(char *path, size_t cap, int depth) {
    int64_t fd = sys_open(path, CALDERA_O_RDONLY);
    if (fd < 0) return 1;
    int status = 0; caldera_user_dirent e; size_t len = strlen(path);
    while (sys_readdir(fd, &e) == 1) {
        if (!strcmp(e.name, ".") || !strcmp(e.name, "..")) continue;
        size_t nl = strlen(e.name);
        int slash = !(len && path[len - 1] == '/');
        if (len + slash + nl + 1 > cap) { eprintf("find: path too long\n"); status = 1; continue; }
        if (slash) path[len] = '/';
        memcpy(path + len + slash, e.name, nl + 1);
        show(path, e.is_dir);
        if (e.is_dir) { if (depth >= 8) eprintf("find: %s: too deep\n", path); else if (walk(path, cap, depth + 1)) status = 1; }
        path[len] = 0;
    }
    sys_close(fd);
    return status;
}
int main(int argc, char **argv) {
    static char path[CALDERA_PATH_MAX];
    const char *start = "."; int i = 1;
    if (i < argc && argv[i][0] != '-') start = argv[i++];
    for (; i < argc; ++i) {
        if (!strcmp(argv[i], "-name") && i + 1 < argc) pat = argv[++i];
        else if (!strcmp(argv[i], "-type") && i + 1 < argc && (argv[i + 1][0] == 'f' || argv[i + 1][0] == 'd')) want_type = argv[++i][0];
        else { eprintf("usage: find [PATH] [-name GLOB] [-type f|d]\n"); return 2; }
    }
    if (strlen(start) >= sizeof path) { eprintf("find: path too long\n"); return 2; }
    memcpy(path, start, strlen(start) + 1);
    caldera_user_stat st;
    if (sys_stat(path, &st) < 0) { eprintf("find: %s: no such file or directory\n", path); return 1; }
    show(path, st.is_dir);
    return st.is_dir ? walk(path, sizeof path, 0) : 0;
}
