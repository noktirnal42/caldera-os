#include "libc.h"
/* ps: every process the kernel knows (including finished ones nobody has waited for yet). */
int main(void) {
    caldera_procinfo pi;
    static const char *const state[] = { "?", "run", "done", "fault", "kill" };
    printf("  PID  PPID STATE      MEM NAME\n");
    for (uint64_t i = 0;; ++i) {
        int64_t r = sys_procinfo(i, &pi);
        if (r < 0) { eprintf("ps: error %d\n", (int)r); return 1; }
        if (r == 0) break;
        printf("%5u %5u %-5s %6u KiB %s\n", pi.pid, pi.ppid, state[pi.state < 5 ? pi.state : 0], (unsigned)(pi.mem_bytes / 1024), pi.name);
    }
    return 0;
}
