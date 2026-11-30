#include "libc.h"
/* touch FILE...: creates empty files that do not exist (existing files are left alone; timestamps are not supported yet). */
int main(int argc, char **argv) {
    int status = 0;
    for (int i = 1; i < argc; ++i) {
        int64_t fd = sys_open(argv[i], CALDERA_O_WRONLY | CALDERA_O_CREAT);
        if (fd < 0) { eprintf("touch: %s: cannot create (error %d)\n", argv[i], (int)fd); status = 1; continue; }
        sys_close(fd);
    }
    return status;
}
