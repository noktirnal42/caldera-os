#ifndef CALDERA_CLOCK_CORE_H
#define CALDERA_CLOCK_CORE_H
#include <stdint.h>
#include "leap.h"
/* The wall clock: a time anchored to the monotonic hardware counter. Pure arithmetic (the counter value and frequency are passed in), so it is
 * host-tested; the kernel wraps it with the RTC driver and the syscalls. `source` says how far to trust the value.
 *  - Internally the clock counts TAI microseconds (continuous: no leap-second steps); UTC / Unix time is derived through the leap-second table (leap.h),
 *    so a leap second can be displayed as 23:59:60 and Unix time stands still during it instead of going back.
 *  - Corrections are applied by SLEWING when small (the clock runs up to 500 ppm fast or slow until the error is gone, never stepping and never going
 *    backwards) and by stepping when the error exceeds 128 ms, like ntpd. A step backwards is the only thing that can make the clock go back. */
enum { CLOCK_NONE = 0, CLOCK_RTC = 1, CLOCK_NTP = 2, CLOCK_MANUAL = 3 };
#define CLOCK_SLEW_PPM 500
#define CLOCK_STEP_LIMIT_US 128000LL
typedef struct {
    int64_t base_tai_us; uint64_t counter0, freq; int source; uint64_t sets;
    int64_t slew_us;                                     /* correction still to apply (positive: the clock is behind and runs fast) */
    uint64_t adjusts, steps;
    caldera_leap_state leap;
} caldera_clock;
#define CLOCK_MIN_PLAUSIBLE 1704067200LL        /* 2024-01-01: anything earlier is "the clock was never set" (RTCs power up at 1970 or a default) */
#define CLOCK_MAX_PLAUSIBLE 4102444800LL        /* 2100-01-01 */
void caldera_clock_init(caldera_clock *c, uint64_t freq);
/* Set the wall time (UTC, microseconds since 1970) as of counter value `counter`, discarding any slew in progress. Refuses implausible times (returns 0). */
int caldera_clock_set(caldera_clock *c, int64_t unix_us, uint64_t counter, int source);
/* UTC (Unix) time in microseconds now, or 0 if the clock was never set. Never goes backwards between calls with increasing counters, except after a
 * backward step. During an inserted leap second it stands still at xx:59:59.999999. */
int64_t caldera_clock_now_us(const caldera_clock *c, uint64_t counter);
int64_t caldera_clock_now_tai_us(const caldera_clock *c, uint64_t counter);       /* the continuous scale (0 if never set) */
int caldera_clock_in_leap_second(const caldera_clock *c, uint64_t counter);        /* 1 while a leap second is being inserted (display 23:59:60) */
/* The measured error `delta_us` (true time minus the clock) is corrected: slewed if the total still to correct is within 128 ms, otherwise the clock is
 * stepped. Returns 1 if it is slewing, 0 if it stepped, negative if refused (clock never set, or the result would be implausible). */
int caldera_clock_adjust(caldera_clock *c, int64_t delta_us, uint64_t counter, int source);
int64_t caldera_clock_slew_remaining(const caldera_clock *c, uint64_t counter);    /* microseconds of correction not yet applied */
/* A leap indicator from an AUTHENTICATED time source: see caldera_leap_note_indicator. */
int caldera_clock_note_leap(caldera_clock *c, int li, uint64_t counter);
#endif
