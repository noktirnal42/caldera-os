#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/timeutil.h"
#include "../kernel/clock_core.h"
#include "../kernel/sntp.h"
#include "../kernel/leap.h"

static size_t unhex(const char *s, uint8_t *o, size_t cap) { size_t n = strlen(s) / 2; assert(n <= cap); for (size_t i = 0; i < n; ++i) { unsigned v; sscanf(s + 2 * i, "%2x", &v); o[i] = (uint8_t)v; } return n; }
static const struct { const char *n; int c; } ERR[] = { {"SHORT", SNTP_E_SHORT}, {"MODE", SNTP_E_MODE}, {"VERSION", SNTP_E_VERSION}, {"STRATUM", SNTP_E_STRATUM}, {"UNSYNC", SNTP_E_UNSYNC}, {"ORIGIN", SNTP_E_ORIGIN}, {"TIME", SNTP_E_TIME}, {"DELAY", SNTP_E_DELAY} };

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *f = fopen(argv[1], "r"); assert(f);
    char line[600]; int ut = 0, ntp = 0, ntp_ok = 0, leapv = 0;
    caldera_leap_state L_plain, L_ins, L_del; caldera_leap_init(&L_plain); caldera_leap_init(&L_ins); caldera_leap_init(&L_del);
    assert(caldera_leap_note_indicator(&L_ins, 1, 1798718400LL) == 1);            /* 2026-12-31 12:00 UTC: an insertion is announced for 2027-01-01 */
    assert(caldera_leap_note_indicator(&L_del, 2, 1814356800LL) == 1);            /* 2027-06-30 12:00 UTC: a deletion for 2027-07-01 */
    while (fgets(line, sizeof line, f)) {
        char *t[8]; int nt = 0; for (char *p = strtok(line, " \n"); p && nt < 8; p = strtok(0, " \n")) t[nt++] = p;
        if (nt < 2) continue;
        if (!strcmp(t[0], "ut")) {
            int64_t u = atoll(t[1]); caldera_datetime d; caldera_unix_to_datetime(u, &d);
            char got[64]; snprintf(got, sizeof got, "%04d-%02d-%02d %02d:%02d:%02d %d", d.year, d.month, d.day, d.hour, d.minute, d.second, d.weekday);
            char want[64]; snprintf(want, sizeof want, "%s %s %s", t[2], t[3], t[4]);
            if (strcmp(got, want)) { fprintf(stderr, "unix %lld: got %s want %s\n", (long long)u, got, want); return 1; }
            assert(caldera_datetime_to_unix(&d) == u && caldera_datetime_valid(&d)); ++ut;
        } else if (!strncmp(t[0], "leap", 4) && (strstr(t[0], "_u2t") || strstr(t[0], "_t2u"))) {
            const caldera_leap_state *st = t[0][4] == 'i' ? &L_ins : t[0][4] == 'd' ? &L_del : &L_plain; int tai_to_unix = strstr(t[0], "_t2u") != 0;
            if (!tai_to_unix) { int64_t u = atoll(t[1]), want = atoll(t[2]), got = caldera_leap_unix_to_tai_us(st, u); if (got != want) { fprintf(stderr, "%s %lld: got %lld want %lld\n", t[0], (long long)u, (long long)got, (long long)want); return 1; } }
            else { int64_t T = atoll(t[1]), want = atoll(t[2]); int in = -1, got_in = 0; (void)in; int64_t got = caldera_leap_tai_to_unix_us(st, T, &got_in);
                   if (got != want || got_in != atoi(t[3])) { fprintf(stderr, "%s %lld: got %lld/%d want %lld/%s\n", t[0], (long long)T, (long long)got, got_in, (long long)want, t[3]); return 1; } }
            ++leapv;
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
    assert(leapv > 30000);
    /* ---- the built-in table: every entry, the second before and at it ---- */
    { caldera_leap_state z; caldera_leap_init(&z);
      assert(caldera_leap_offset_at_unix(&z, 63072000LL - 1) == 10 && caldera_leap_offset_at_unix(&z, 78796799LL) == 10 && caldera_leap_offset_at_unix(&z, 78796800LL) == 11);
      assert(caldera_leap_offset_at_unix(&z, 1483228799LL) == 36 && caldera_leap_offset_at_unix(&z, 1483228800LL) == 37 && caldera_leap_offset_at_unix(&z, 1796049432LL) == 37);
      assert(!caldera_leap_expired(1796049432LL) && caldera_leap_expired(1814140800LL) && caldera_leap_expired(1814140800LL - 1) == 0 && caldera_leap_expired(4000000000LL)); }
    /* ---- the 2016-12-31 leap second as a real clock would see it (the table's last entry), through the 2026 announcement logic ---- */
    { caldera_clock c; caldera_clock_init(&c, 1000000); int64_t t0 = 1798761600LL - 4;      /* 2026-12-31 23:59:56 UTC */
      assert(caldera_clock_set(&c, t0 * 1000000, 0, CLOCK_RTC));
      assert(caldera_clock_note_leap(&c, 1, 0) == 1 && caldera_leap_pending(&c.leap, t0) == 1);               /* learned from an authenticated server */
      assert(caldera_clock_note_leap(&c, 1, 0) == 0);                                                          /* the same news again changes nothing */
      int64_t tai_prev = 0; int saw_leap = 0;
      for (uint64_t k = 0; k < 14; ++k) {                                                                       /* half-second steps from 23:59:56 to 00:00:02.5 */
          uint64_t ctr = k * 500000; int64_t u = caldera_clock_now_us(&c, ctr), tai = caldera_clock_now_tai_us(&c, ctr); int in = caldera_clock_in_leap_second(&c, ctr);
          assert(tai == t0 * 1000000 + 37 * 1000000LL + (int64_t)k * 500000);                                    /* TAI never steps: exactly the counter, 37 s ahead */
          if (k) assert(tai - tai_prev == 500000);
          tai_prev = tai;
          if (k < 8) { assert(!in && u == t0 * 1000000 + (int64_t)k * 500000); }                                 /* before the leap second: ordinary time up to 23:59:59.5 */
          else if (k < 10) { ++saw_leap; assert(in && u == 1798761599LL * 1000000 + 999999); }                  /* UTC stands still at 23:59:59.999999 while 23:59:60 passes */
          else { assert(!in && u == 1798761600LL * 1000000 + ((int64_t)k - 10) * 500000); }                      /* then 00:00:00.0, 00:00:00.5, ... */
      }
      assert(saw_leap == 2);                                                                                      /* one second = two half-second samples */
      /* afterwards UTC is one second behind where it would be without the leap second */
      assert(caldera_clock_now_us(&c, 8000000) == (t0 + 8 - 1) * 1000000 && !caldera_clock_in_leap_second(&c, 8000000));
      /* li=0 before the event cancels it (an authenticated "no leap second after all") */
      caldera_clock c2; caldera_clock_init(&c2, 1000000); caldera_clock_set(&c2, t0 * 1000000, 0, CLOCK_RTC); caldera_clock_note_leap(&c2, 1, 0); assert(caldera_clock_note_leap(&c2, 0, 0) == 1 && caldera_leap_pending(&c2.leap, t0) == 0);
      assert(caldera_clock_now_us(&c2, 8000000) == (t0 + 8) * 1000000); }
    /* indicators that must be ignored: not a month end, unsynchronised, unset clock, table already has it, table of dynamic events full */
    { caldera_clock c; caldera_clock_init(&c, 1000000); assert(caldera_clock_note_leap(&c, 1, 0) == 0);          /* never set */
      caldera_clock_set(&c, 1796049432LL * 1000000, 0, CLOCK_RTC);                                              /* 2026-11-30 */
      assert(caldera_clock_note_leap(&c, 1, 0) == 0 && caldera_clock_note_leap(&c, 2, 0) == 0 && caldera_clock_note_leap(&c, 3, 0) == 0 && caldera_clock_note_leap(&c, 0, 0) == 0 && caldera_clock_note_leap(&c, 7, 0) == 0);
      caldera_clock_set(&c, 1798718400LL * 1000000, 0, CLOCK_RTC); assert(caldera_clock_note_leap(&c, 3, 0) == 0 && caldera_leap_pending(&c.leap, 1798718400LL) == 0);
      assert(caldera_clock_note_leap(&c, 2, 0) == 1 && caldera_leap_pending(&c.leap, 1798718400LL) == -1);       /* a deletion is announced... */
      assert(caldera_clock_note_leap(&c, 1, 0) == 1 && caldera_leap_pending(&c.leap, 1798718400LL) == 1);        /* ...and then corrected to an insertion */
      assert(c.leap.ndyn == 1); }
    /* ---- slewing ---- */
    { caldera_clock c; caldera_clock_init(&c, 62500000ULL); int64_t base = 1796049432LL * 1000000;
      assert(caldera_clock_adjust(&c, 1000, 0, CLOCK_NTP) == -1);                                              /* an unset clock cannot be adjusted, only set */
      assert(caldera_clock_set(&c, base, 1000, CLOCK_RTC));
      assert(caldera_clock_adjust(&c, 50000, 1000, CLOCK_NTP) == 1 && c.source == CLOCK_NTP && caldera_clock_slew_remaining(&c, 1000) == 50000);
      uint64_t sec = 62500000ULL;
      assert(caldera_clock_now_us(&c, 1000) == base);                                                          /* the clock does not jump */
      assert(caldera_clock_now_us(&c, 1000 + sec) == base + 1000000 + 500);                                    /* after 1 s it has gained 500 microseconds: 500 ppm */
      assert(caldera_clock_slew_remaining(&c, 1000 + sec) == 50000 - 500);
      assert(caldera_clock_now_us(&c, 1000 + 100 * sec) == base + 100000000 + 50000 && caldera_clock_slew_remaining(&c, 1000 + 100 * sec) == 0);   /* 100 s later the 50 ms are in */
      assert(caldera_clock_now_us(&c, 1000 + 1000 * sec) == base + 1000000000 + 50000);                          /* and it keeps the right time afterwards */
      /* a second correction while the first is still in progress adds to it */
      assert(caldera_clock_set(&c, base, 0, CLOCK_RTC)); assert(caldera_clock_adjust(&c, 40000, 0, CLOCK_NTP) == 1);
      assert(caldera_clock_adjust(&c, 30000, 20 * sec, CLOCK_NTP) == 1);                                       /* after 20 s: 10 ms applied, 30 ms remain, 30 more arrive */
      assert(caldera_clock_slew_remaining(&c, 20 * sec) == 60000);
      assert(caldera_clock_now_us(&c, 20 * sec) == base + 20 * 1000000 + 10000 && caldera_clock_now_us(&c, 140 * sec) == base + 140000000 + 70000);
      /* a clock that is ahead slows down (never below 1 - 500 ppm, so it still moves forward) */
      assert(caldera_clock_set(&c, base, 0, CLOCK_RTC)); assert(caldera_clock_adjust(&c, -64000, 0, CLOCK_NTP) == 1);
      assert(caldera_clock_now_us(&c, 10 * sec) == base + 10000000 - 5000 && caldera_clock_now_us(&c, 200 * sec) == base + 200000000 - 64000);
      { int64_t prev = 0; for (uint64_t k = 0; k < 20000; ++k) { int64_t v = caldera_clock_now_us(&c, k * 9999991ULL); assert(v >= prev); prev = v; } }       /* monotone throughout */
      /* more than 128 ms is stepped, in either direction; the limit itself is still slewed */
      assert(caldera_clock_set(&c, base, 0, CLOCK_RTC)); assert(caldera_clock_adjust(&c, 128000, 0, CLOCK_NTP) == 1 && c.steps == 0);
      assert(caldera_clock_set(&c, base, 0, CLOCK_RTC)); assert(caldera_clock_adjust(&c, 128001, 0, CLOCK_NTP) == 0 && caldera_clock_now_us(&c, 0) == base + 128001 && caldera_clock_slew_remaining(&c, 0) == 0 && c.steps == 1);
      assert(caldera_clock_adjust(&c, -5000000, 0, CLOCK_NTP) == 0 && caldera_clock_now_us(&c, 0) == base + 128001 - 5000000);
      assert(caldera_clock_adjust(&c, 86400LL * 1000000, 0, CLOCK_NTP) == 0 && caldera_clock_now_us(&c, 0) == base + 128001 - 5000000 + 86400LL * 1000000);
      /* refused: a result outside 2024-2100 changes nothing */
      { int64_t before = caldera_clock_now_us(&c, 5 * sec); assert(caldera_clock_adjust(&c, -86400LL * 1000000 * 365 * 3, 5 * sec, CLOCK_NTP) == -2 && caldera_clock_now_us(&c, 5 * sec) == before); }
      /* set discards a slew in progress */
      assert(caldera_clock_adjust(&c, 1000, 0, CLOCK_NTP) == 1 && caldera_clock_set(&c, base, 0, CLOCK_MANUAL) && caldera_clock_slew_remaining(&c, 0) == 0 && caldera_clock_now_us(&c, sec) == base + 1000000);
      /* property: random corrections at random times keep the clock monotone (apart from steps) and the bookkeeping exact */
      srand(5); assert(caldera_clock_set(&c, base, 0, CLOCK_RTC)); uint64_t ctr = 0; int64_t prev = caldera_clock_now_us(&c, 0), owed = 0;
      for (int i = 0; i < 200000; ++i) {
          ctr += (uint64_t)(rand() % 3000000);
          int64_t before = caldera_clock_now_us(&c, ctr), rem = caldera_clock_slew_remaining(&c, ctr); assert(before >= prev); prev = before;
          if (rand() % 5 == 0) { int64_t d = (rand() % 100000) - 50000; int r = caldera_clock_adjust(&c, d, ctr, CLOCK_NTP); assert(r == 1); assert(caldera_clock_now_us(&c, ctr) == before && caldera_clock_slew_remaining(&c, ctr) == rem + d); owed += d; }
          int64_t rm = caldera_clock_slew_remaining(&c, ctr); assert(rm <= 128000 && rm >= -128000);
          if (rm > 128000 - 50000 || rm < -128000 + 50000) { assert(caldera_clock_adjust(&c, -rm, ctr, CLOCK_NTP) == 1 && caldera_clock_slew_remaining(&c, ctr) == 0); }
      }
      (void)owed; }
    printf("clock: %d date conversions, %d SNTP replies (%d accepted) and %d leap-second conversions agree with Python; slewing and leap-second clock behaviour ok\n", ut, ntp, ntp_ok, leapv);
    return 0;
}
