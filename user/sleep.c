#include "libc.h"
/* sleep SECONDS: pauses (whole seconds, or milliseconds with a trailing "ms"). */
int main(int argc, char **argv) {
    if (argc != 2) { eprintf("usage: sleep SECONDS | sleep Nms\n"); return 2; }
    size_t l = strlen(argv[1]); int ms = l > 2 && !strcmp(argv[1] + l - 2, "ms");
    int64_t v = atoi(argv[1]);
    if (v < 0 || (argv[1][0] < '0' || argv[1][0] > '9')) { eprintf("sleep: bad time\n"); return 2; }
    int64_t r = sys_sleep((uint64_t)(ms ? v : v * 1000));
    if (r < 0) { eprintf("sleep: failed (error %d)\n", (int)r); return 1; }
    return 0;
}
