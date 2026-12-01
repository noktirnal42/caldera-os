#include "libc.h"
#include "timeutil.h"
int main(int argc, char **argv) {
    int longfmt = 0, first = 1;
    if (argc > 1 && !strcmp(argv[1], "-l")) { longfmt = 1; first = 2; }
    const char *path = first < argc ? argv[first] : ".";          /* the working directory */
    int64_t fd = sys_open(path, CALDERA_O_RDONLY);
    if (fd < 0) { eprintf("ls: %s: cannot open (error %d)\n", path, (int)fd); return 1; }
    caldera_user_stat st;
    if (sys_fstat(fd, &st) == 0 && !st.is_dir) { printf("%s\n", path); sys_close(fd); return 0; }     /* a plain file: just its name */
    caldera_user_dirent e;
    int64_t r;
    while ((r = sys_readdir(fd, &e)) == 1) {
        if (longfmt) { char when[20]; if (e.mtime) caldera_format_iso(e.mtime, when); else { memcpy(when, "                   ", 20); } printf("%c %8u %s %s%s\n", e.is_dir ? 'd' : '-', e.size, when, e.name, e.is_dir ? "/" : ""); }
        else printf("%s%s\n", e.name, e.is_dir ? "/" : "");
    }
    sys_close(fd);
    return r < 0 ? 1 : 0;
}
