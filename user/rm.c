#include "libc.h"
int main(int argc, char **argv) {
    int status = 0;
    if (argc < 2) { eprintf("usage: rm PATH...\n"); return 2; }
    for (int i = 1; i < argc; ++i) { int64_t r = sys_unlink(argv[i]); if (r < 0) { eprintf("rm: %s: error %d\n", argv[i], (int)r); status = 1; } }
    return status;
}
