#include "libc.h"
/* sysinfo: interface version, memory, processes and uptime as the kernel reports them. */
int main(void) {
    caldera_sysinfo si;
    int64_t r = sys_sysinfo(&si);
    if (r < 0) { eprintf("sysinfo: error %d\n", (int)r); return 1; }
    printf("abi %u (syscalls up to %u)\nup %u s\nmemory %u KiB total, %u KiB free\nprocesses %u of %u, windows up to %u, descriptors per process %u, cpus %u\n",
           si.abi_version, si.syscall_max, (unsigned)(si.uptime_ms / 1000), (unsigned)(si.mem_total / 1024), (unsigned)(si.mem_free / 1024), si.procs_used, si.procs_max, si.windows_max, si.fds_max, si.cpus);
    return 0;
}
