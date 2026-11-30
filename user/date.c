#include "libc.h"
#include "timeutil.h"
/* date [-u] [-t] [-v] [-d @UNIXSECONDS] [-s UNIXSECONDS]
 *   (nothing)  the local time in the system's time zone (see tz), with its offset and where the clock came from
 *   -u         UTC          -t  TAI (the continuous scale: UTC plus the leap seconds so far)
 *   -d @N      the instant N (Unix seconds) shown in the system's zone, no clock needed
 *   -v         also: the leap-second state, any slew in progress, the zone's rules now
 *   -s N       set the clock to Unix second N (needs the TIME right; steps, does not slew)
 * A leap second being inserted is shown as :60. Exit: 0 ok, 1 the clock was never set, 2 usage, 3 refused. */
static void fmt(int64_t unix_s, int leap, char out[24]) { caldera_format_iso(unix_s, out); if (leap) { out[17] = '6'; out[18] = '0'; } }
static void offstr(int32_t off, char out[12]) {
    int a = off < 0 ? -off : off; int h = a / 3600, m = a % 3600 / 60;
    out[0] = off < 0 ? '-' : '+'; out[1] = (char)('0' + h / 10); out[2] = (char)('0' + h % 10); out[3] = ':'; out[4] = (char)('0' + m / 10); out[5] = (char)('0' + m % 10); out[6] = 0;
}
int main(int argc, char **argv) {
    int utc = 0, tai = 0, verbose = 0; int64_t at = 0; int have_at = 0, i = 1;
    for (; i < argc && argv[i][0] == '-'; ++i) {
        if (!strcmp(argv[i], "-s") && i + 1 < argc) {
            int64_t s = atoi(argv[++i]);
            int64_t r = sys_clock_set(s * 1000000, 3);
            if (r == CALDERA_E_PERM) { eprintf("date: this program may not set the clock\n"); return 3; }
            if (r < 0) { eprintf("date: the kernel refused that time (error %d; it must lie between 2024 and 2100)\n", (int)r); return 3; }
            return 0;
        }
        else if (!strcmp(argv[i], "-u")) utc = 1; else if (!strcmp(argv[i], "-t")) tai = 1; else if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "-d") && i + 1 < argc && argv[i + 1][0] == '@') { at = atoi(argv[++i] + 1); have_at = 1; }
        else { eprintf("usage: date [-u] [-t] [-v] [-d @UNIXSECONDS] [-s UNIXSECONDS]\n"); return 2; }
    }
    if (i != argc) { eprintf("usage: date [-u] [-t] [-v] [-d @UNIXSECONDS] [-s UNIXSECONDS]\n"); return 2; }
    char b[24], o[12];
    if (have_at) {
        caldera_zone_query q = { at, 0, 0, "" };
        if (sys_clock_zoneat(&q) < 0) { eprintf("date: cannot look up the zone\n"); return 1; }
        fmt(at + (utc ? 0 : q.utoff), 0, b);
        if (utc) printf("%s UTC\n", b); else { offstr(q.utoff, o); printf("%s %s (UTC%s%s)\n", b, q.abbr, o, q.isdst ? ", daylight saving time" : ""); }
        return 0;
    }
    caldera_time_info ti;
    if (sys_clock_info(&ti) < 0 || ti.source == 0) { eprintf("date: the clock has never been set (no RTC reading and no NTP): run ntp -s SERVER\n"); return 1; }
    static const char *src[] = { "none", "rtc", "ntp", "manual" };
    int leap = (ti.flags & CALDERA_TIME_LEAP_NOW) != 0;
    if (tai) { fmt((int64_t)(ti.tai_us / 1000000) , 0, b); printf("%s TAI (TAI-UTC = %d s, clock source: %s)\n", b, (int)ti.tai_minus_utc, src[ti.source & 3]); }
    else if (utc || ti.utoff == 0) { fmt((int64_t)ti.seconds, leap, b); printf("%s %s (clock source: %s, unix %d)\n", b, utc ? "UTC" : ti.abbr, src[ti.source & 3], (int)ti.seconds); }
    else { fmt((int64_t)ti.seconds + ti.utoff, leap, b); offstr(ti.utoff, o); printf("%s %s (UTC%s%s, clock source: %s, unix %d)\n", b, ti.abbr, o, ti.isdst ? ", daylight saving time" : "", src[ti.source & 3], (int)ti.seconds); }
    if (verbose) {
        printf("tai-utc: %d s%s%s%s\n", (int)ti.tai_minus_utc, (ti.flags & CALDERA_TIME_LEAP_NOW) ? " (a leap second is being inserted now)" : "", (ti.flags & CALDERA_TIME_LEAP_INSERT) ? " (a leap second will be inserted at the next UTC midnight)" : "", (ti.flags & CALDERA_TIME_LEAP_DELETE) ? " (a leap second will be deleted at the next UTC midnight)" : "");
        if (ti.flags & CALDERA_TIME_LEAP_STALE) printf("leap-second table: past its expiry; later leap seconds are unknown unless an authenticated server announces them\n");
        if (ti.flags & CALDERA_TIME_SLEWING) printf("slew: %d us still being applied at up to 500 ppm\n", (int)ti.slew_us);
        printf("zone: %s utoff %d s%s\n", ti.abbr, (int)ti.utoff, ti.isdst ? " (daylight saving time)" : "");
    }
    return 0;
}
