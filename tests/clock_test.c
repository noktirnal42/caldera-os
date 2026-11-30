#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/timeutil.h"
#include "../kernel/clock_core.h"
#include "../kernel/sntp.h"

static size_t unhex(const char *s, uint8_t *o, size_t cap) { size_t n = strlen(s) / 2; assert(n <= cap); for (size_t i = 0; i < n; ++i) { unsigned v; sscanf(s + 2 * i, "%2x", &v); o[i] = (uint8_t)v; } return n; }
static const struct { const char *n; int c; } ERR[] = { {"SHORT", SNTP_E_SHORT}, {"MODE", SNTP_E_MODE}, {"VERSION", SNTP_E_VERSION}, {"STRATUM", SNTP_E_STRATUM}, {"UNSYNC", SNTP_E_UNSYNC}, {"ORIGIN", SNTP_E_ORIGIN}, {"TIME", SNTP_E_TIME}, {"DELAY", SNTP_E_DELAY} };

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *f = fopen(argv[1], "r"); assert(f);
    char line[600]; int ut = 0, ntp = 0, ntp_ok = 0;
    while (fgets(line, sizeof line, f)) {
        char *t[8]; int nt = 0; for (char *p = strtok(line, " \n"); p && nt < 8; p = strtok(0, " \n")) t[nt++] = p;
        if (nt < 2) continue;
        if (!strcmp(t[0], "ut")) {
            int64_t u = atoll(t[1]); caldera_datetime d; caldera_unix_to_datetime(u, &d);
            char got[64]; snprintf(got, sizeof got, "%04d-%02d-%02d %02d:%02d:%02d %d", d.year, d.month, d.day, d.hour, d.minute, d.second, d.weekday);
            char want[64]; snprintf(want, sizeof want, "%s %s %s", t[2], t[3], t[4]);
            if (strcmp(got, want)) { fprintf(stderr, "unix %lld: got %s want %s\n", (long long)u, got, want); return 1; }
            assert(caldera_datetime_to_unix(&d) == u && caldera_datetime_valid(&d)); ++ut;
        } else if (!strcmp(t[0], "ntp")) {
            uint8_t pkt[100]; size_t n = unhex(t[1], pkt, sizeof pkt); uint64_t t1 = strtoull(t[2], 0, 10), t4 = strtoull(t[3], 0, 10);
            caldera_sntp_result r; int rc = caldera_sntp_parse_response(pkt, n, t1, t4, &r);
            if (!strcmp(t[4], "OK")) {
                int64_t off = atoll(t[5]), dly = atoll(t[6]);
                if (rc != SNTP_OK || r.offset_us != off || r.delay_us != dly) { fprintf(stderr, "ntp: wanted OK off=%lld delay=%lld, got rc=%d off=%lld delay=%lld\n", (long long)off, (long long)dly, rc, (long long)r.offset_us, (long long)r.delay_us); return 1; }
                ++ntp_ok;
            } else {
                int want = 0; for (unsigned i = 0; i < sizeof ERR / sizeof ERR[0]; ++i) if (!strcmp(ERR[i].n, t[5])) want = ERR[i].c;
                if (rc != want) { fprintf(stderr, "ntp: wanted %s (%d), got %d (%s)\n", t[5], want, rc, caldera_sntp_error(rc)); return 1; }
            }
            ++ntp;
        }
    }
    fclose(f);
    /* formatting */
    { char b[20]; caldera_format_iso(1796049432LL, b); assert(!strcmp(b, "2026-11-30 14:37:12")); caldera_format_bar(1796049432LL, b); assert(!strcmp(b, "Mon Nov 30  14:37"));
      caldera_format_iso(0, b); assert(!strcmp(b, "1970-01-01 00:00:00")); caldera_datetime bad = { 2026, 2, 29, 0, 0, 0, 0 }; assert(!caldera_datetime_valid(&bad)); bad.year = 2028; assert(caldera_datetime_valid(&bad));
      bad.month = 13; assert(!caldera_datetime_valid(&bad)); caldera_datetime c1 = { 2100, 2, 29, 0, 0, 0, 0 }, c2 = { 2000, 2, 29, 0, 0, 0, 0 }; assert(!caldera_datetime_valid(&c1) && caldera_datetime_valid(&c2)); }
    /* the request */
    { uint8_t q[48]; caldera_sntp_build_request(q, 0x1122334455667788ULL); assert(q[0] == 0x23 && q[40] == 0x11 && q[47] == 0x88 && q[1] == 0); for (int i = 2; i < 40; ++i) assert(!q[i]); }
    /* round trip of the fixed-point format */
    for (int64_t u = 1704067200LL * 1000000; u < 4000000000LL * 1000000; u += 7919LL * 1000003LL) { int64_t back = caldera_sntp_unix_us_from_fixed(caldera_sntp_fixed_from_unix_us(u)); assert(back <= u && u - back <= 1); }
    /* the clock */
    { caldera_clock c; caldera_clock_init(&c, 62500000); assert(caldera_clock_now_us(&c, 123456) == 0 && c.source == CLOCK_NONE);                       /* never set: no time */
      assert(!caldera_clock_set(&c, 5LL * 1000000, 0, CLOCK_RTC) && c.source == CLOCK_NONE);                                                          /* the RTC's 1970 default is refused */
      assert(!caldera_clock_set(&c, (CLOCK_MAX_PLAUSIBLE + 1) * 1000000LL, 0, CLOCK_NTP));
      int64_t base = 1796049432LL * 1000000; assert(caldera_clock_set(&c, base, 1000, CLOCK_RTC) && c.source == CLOCK_RTC);
      assert(caldera_clock_now_us(&c, 1000) == base && caldera_clock_now_us(&c, 1000 + 62500000) == base + 1000000 && caldera_clock_now_us(&c, 1000 + 31250000) == base + 500000);
      int64_t prev = 0; for (uint64_t k = 0; k < 100000; ++k) { int64_t v = caldera_clock_now_us(&c, 1000 + k * 37501); assert(v >= prev); prev = v; }          /* monotone */
      uint64_t years = 62500000ULL * 3600 * 24 * 365 * 30; assert(caldera_clock_now_us(&c, 1000 + years) == base + 30LL * 365 * 24 * 3600 * 1000000LL);    /* 30 years of uptime: no overflow */
      assert(caldera_clock_set(&c, base + 99 * 1000000LL, 5000, CLOCK_NTP) && c.source == CLOCK_NTP && c.sets == 2 && caldera_clock_now_us(&c, 5000) == base + 99 * 1000000LL); }
    printf("clock: %d date conversions and %d SNTP replies (%d accepted) agree with Python; clock arithmetic ok\n", ut, ntp, ntp_ok);
    return 0;
}
