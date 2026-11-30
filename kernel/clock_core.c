#include "clock_core.h"

void caldera_clock_init(caldera_clock *c, uint64_t freq) {
    c->base_tai_us = 0; c->counter0 = 0; c->freq = freq ? freq : 1; c->source = CLOCK_NONE; c->sets = 0; c->slew_us = 0; c->adjusts = 0; c->steps = 0;
    caldera_leap_init(&c->leap);
}
static int64_t plausible_us(int64_t us) { return us >= CLOCK_MIN_PLAUSIBLE * 1000000LL && us <= CLOCK_MAX_PLAUSIBLE * 1000000LL; }
int caldera_clock_set(caldera_clock *c, int64_t unix_us, uint64_t counter, int source) {
    if (!plausible_us(unix_us)) return 0;
    c->base_tai_us = caldera_leap_unix_to_tai_us(&c->leap, unix_us); c->counter0 = counter; c->source = source; c->slew_us = 0; ++c->sets;
    return 1;
}
static int64_t elapsed_us(const caldera_clock *c, uint64_t counter) {
    uint64_t d = counter - c->counter0;                              /* unsigned: a counter before the anchor would wrap, which callers do not do */
    uint64_t secs = d / c->freq, rem = d % c->freq;                  /* split so the multiplication cannot overflow for years of uptime */
    return (int64_t)(secs * 1000000ULL + rem * 1000000ULL / c->freq);
}
/* How much of the pending correction has been applied after `el` microseconds of running at 500 ppm: never more than is pending. */
static int64_t applied(const caldera_clock *c, int64_t el) {
    int64_t mag = c->slew_us < 0 ? -c->slew_us : c->slew_us, a;
    if (el > mag * (1000000 / CLOCK_SLEW_PPM)) a = mag; else a = el * CLOCK_SLEW_PPM / 1000000;
    return c->slew_us < 0 ? -a : a;
}
int64_t caldera_clock_now_tai_us(const caldera_clock *c, uint64_t counter) {
    if (c->source == CLOCK_NONE) return 0;
    int64_t el = elapsed_us(c, counter);
    return c->base_tai_us + el + applied(c, el);
}
int64_t caldera_clock_now_us(const caldera_clock *c, uint64_t counter) {
    if (c->source == CLOCK_NONE) return 0;
    return caldera_leap_tai_to_unix_us(&c->leap, caldera_clock_now_tai_us(c, counter), 0);
}
int caldera_clock_in_leap_second(const caldera_clock *c, uint64_t counter) {
    int in = 0;
    if (c->source != CLOCK_NONE) caldera_leap_tai_to_unix_us(&c->leap, caldera_clock_now_tai_us(c, counter), &in);
    return in;
}
int64_t caldera_clock_slew_remaining(const caldera_clock *c, uint64_t counter) {
    if (c->source == CLOCK_NONE) return 0;
    return c->slew_us - applied(c, elapsed_us(c, counter));
}
int caldera_clock_adjust(caldera_clock *c, int64_t delta_us, uint64_t counter, int source) {
    if (c->source == CLOCK_NONE) return -1;
    int64_t el = elapsed_us(c, counter), now = c->base_tai_us + el + applied(c, el), remaining = c->slew_us - applied(c, el) + delta_us;
    int64_t mag = remaining < 0 ? -remaining : remaining;
    int stepped = mag > CLOCK_STEP_LIMIT_US;
    int64_t target_tai = now + (stepped ? remaining : 0);
    int64_t target_unix = caldera_leap_tai_to_unix_us(&c->leap, now + remaining, 0);        /* where the clock will be once the whole correction is in */
    if (!plausible_us(target_unix)) return -2;
    c->base_tai_us = target_tai; c->counter0 = counter; c->slew_us = stepped ? 0 : remaining; c->source = source; ++c->adjusts;
    if (stepped) ++c->steps;
    return stepped ? 0 : 1;
}
int caldera_clock_note_leap(caldera_clock *c, int li, uint64_t counter) {
    if (c->source == CLOCK_NONE) return 0;
    return caldera_leap_note_indicator(&c->leap, li, caldera_clock_now_us(c, counter) / 1000000);
}
