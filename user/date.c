#include "libc.h"
#include "timeutil.h"
/* date [-u | -s UNIXSECONDS]: print the wall clock (UTC; there are no time zones yet) and where it came from, or set it (needs the TIME right).
 * Exit: 0 ok, 1 the clock was never set, 2 usage, 3 refused. */
int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "-s")) {
        int64_t s = atoi(argv[2]);
        int64_t r = sys_clock_set(s * 1000000, 3);
        if (r == CALDERA_E_PERM) { eprintf("date: this program may not set the clock\n"); return 3; }
        if (r < 0) { eprintf("date: the kernel refused that time (error %d; it must lie between 2024 and 2100)\n", (int)r); return 3; }
        return 0;
    }
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "-u"))) { eprintf("usage: date [-u | -s UNIXSECONDS]\n"); return 2; }
    caldera_clock_info ci;
    if (sys_clock_get(&ci) < 0 || ci.source == 0) { eprintf("date: the clock has never been set (no RTC reading and no NTP): run ntp -s SERVER\n"); return 1; }
    char b[20]; caldera_format_iso((int64_t)ci.seconds, b);
    static const char *src[] = { "none", "rtc", "ntp", "manual" };
    printf("%s UTC (clock source: %s, unix %d)\n", b, src[ci.source & 3], (int)ci.seconds);
    return 0;
}
