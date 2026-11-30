#include "libc.h"
/* uptime: milliseconds since boot, as seconds with milliseconds. */
int main(void) {
    int64_t t = sys_time();
    if (t < 0) { eprintf("uptime: no clock (error %d)\n", (int)t); return 1; }
    printf("up %d.%03d s\n", (int)(t / 1000), (int)(t % 1000));
    return 0;
}
