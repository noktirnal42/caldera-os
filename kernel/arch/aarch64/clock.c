#include "clock.h"
#include "timer.h"
#include "mmu.h"
#include "../../clock_core.h"
#include "../../tz.h"
#include "../../abi.h"

#define PL031_BASE 0x09010000ULL
static caldera_clock clk; static int rtc_found;

void caldera_wall_boot(void) {
    caldera_clock_init(&clk, caldera_counter_frequency());
    rtc_found = 0;
    if (!caldera_mmu_map_device(PL031_BASE, 0x1000)) return;
    volatile UINT32 *r = (volatile UINT32 *)(UINTN)PL031_BASE;
    if ((r[0xFE0 / 4] & 0xFF) != 0x31) return;                       /* PrimeCell PeriphID0 of the PL031 */
    rtc_found = 1;
    UINT64 now = caldera_counter_read();
    caldera_clock_set(&clk, (INT64)r[0] * 1000000LL, now, CLOCK_RTC);   /* DR: seconds since 1970 */
}
int64_t caldera_wall_now_us(void) { return caldera_clock_now_us(&clk, caldera_counter_read()); }
int caldera_wall_source(void) { return clk.source; }
int caldera_wall_set_us(int64_t us, int source) { return caldera_clock_set(&clk, us, caldera_counter_read(), source); }
int caldera_wall_rtc_present(void) { return rtc_found; }

int caldera_wall_adjust_us(int64_t delta_us, int source) { return caldera_clock_adjust(&clk, delta_us, caldera_counter_read(), source); }
int caldera_wall_note_leap(int li) { return caldera_clock_note_leap(&clk, li, caldera_counter_read()); }
int caldera_wall_in_leap_second(void) { return caldera_clock_in_leap_second(&clk, caldera_counter_read()); }

static caldera_tz zone;                                                   /* the local time zone: UTC until a TZif file is loaded */
int caldera_zone_load(const uint8_t *tzif, uint64_t len) {
    static caldera_tz candidate;                                          /* a refused file must leave the zone that was in force untouched */
    int rc = caldera_tz_load(&candidate, tzif, (size_t)len);
    if (rc == TZ_OK) zone = candidate;
    return rc;
}
void caldera_zone_at(int64_t unix_s, int32_t *utoff, int32_t *isdst, char abbr[8]) {
    int o, d; if (!zone.loaded) caldera_tz_set_utc(&zone);
    caldera_tz_at(&zone, unix_s, &o, &d, abbr); *utoff = o; *isdst = d;
}
void caldera_wall_fill_info(struct caldera_time_info_s *out) {
    caldera_time_info *ti = (caldera_time_info *)out; UINT64 ctr = caldera_counter_read();
    int64_t us = caldera_clock_now_us(&clk, ctr), unix_s = us / 1000000;
    ti->seconds = us > 0 ? (uint64_t)unix_s : 0; ti->micros = us > 0 ? (uint32_t)(us % 1000000) : 0; ti->source = (uint32_t)clk.source;
    ti->tai_us = caldera_clock_now_tai_us(&clk, ctr); ti->tai_minus_utc = us > 0 ? caldera_leap_offset_at_unix(&clk.leap, unix_s) : 0;
    ti->flags = 0;
    if (us > 0) {
        if (caldera_clock_in_leap_second(&clk, ctr)) ti->flags |= CALDERA_TIME_LEAP_NOW;
        int pend = caldera_leap_pending(&clk.leap, unix_s); if (pend > 0) ti->flags |= CALDERA_TIME_LEAP_INSERT; else if (pend < 0) ti->flags |= CALDERA_TIME_LEAP_DELETE;
        if (caldera_leap_expired(unix_s)) ti->flags |= CALDERA_TIME_LEAP_STALE;
    }
    int64_t rem = caldera_clock_slew_remaining(&clk, ctr); ti->slew_us = rem; if (rem) ti->flags |= CALDERA_TIME_SLEWING;
    int32_t o, d; caldera_zone_at(unix_s, &o, &d, ti->abbr); ti->utoff = o; ti->isdst = d;
}
