#ifndef CALDERA_CLOCK_CORE_H
#define CALDERA_CLOCK_CORE_H
#include <stdint.h>
/* The wall clock: a Unix time anchored to the monotonic hardware counter. Pure arithmetic (the counter value and frequency are passed in), so it is
 * host-tested; the kernel wraps it with the RTC driver and the syscalls. `source` says how far to trust the value. */
enum { CLOCK_NONE = 0, CLOCK_RTC = 1, CLOCK_NTP = 2, CLOCK_MANUAL = 3 };
typedef struct { int64_t base_us; uint64_t counter0, freq; int source; uint64_t sets; } caldera_clock;
#define CLOCK_MIN_PLAUSIBLE 1704067200LL        /* 2024-01-01: anything earlier is "the clock was never set" (RTCs power up at 1970 or a default) */
#define CLOCK_MAX_PLAUSIBLE 4102444800LL        /* 2100-01-01 */
void caldera_clock_init(caldera_clock *c, uint64_t freq);
/* Set the wall time (microseconds since 1970) as of counter value `counter`. Refuses implausible times (returns 0). */
int caldera_clock_set(caldera_clock *c, int64_t unix_us, uint64_t counter, int source);
/* Wall time in microseconds now, or 0 if the clock was never set. Never goes backwards between calls with increasing counters. */
int64_t caldera_clock_now_us(const caldera_clock *c, uint64_t counter);
#endif
