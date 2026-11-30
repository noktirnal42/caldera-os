#include "libc.h"
/* random [-w] [N]: print N random bytes (default 16, at most 1024) as hex from the kernel generator (getrandom).
 * Without -w it refuses when the kernel has no hardware seed (exit 2); -w accepts non-hardware output and says so. */
int main(int argc, char **argv) {
    unsigned flags = 0; int n = 16;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-w")) flags = CALDERA_GRND_WEAK;
        else { n = atoi(argv[i]); if (n < 1 || n > 1024) { eprintf("usage: random [-w] [N<=1024]\n"); return 1; } }
    }
    uint8_t buf[1024];
    int have = 0;
    while (have < n) {
        int64_t r = sys_getrandom(buf + have, (uint64_t)(n - have > 256 ? 256 : n - have), flags);
        if (r == CALDERA_E_NORANDOM) { eprintf("random: the kernel has no hardware random source (try -w only for non-secret data)\n"); return 2; }
        if (r <= 0) { eprintf("random: getrandom failed (%d)\n", (int)r); return 1; }
        have += (int)r;
    }
    static const char hx[] = "0123456789abcdef";
    char line[2 * 1024 + 2];
    for (int i = 0; i < n; ++i) { line[2 * i] = hx[buf[i] >> 4]; line[2 * i + 1] = hx[buf[i] & 15]; }
    line[2 * n] = '\n'; line[2 * n + 1] = 0;
    sys_write(1, line, (uint64_t)(2 * n + 1));
    return 0;
}
