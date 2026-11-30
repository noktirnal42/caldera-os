#include "clock_core.h"

void caldera_clock_init(caldera_clock *c, uint64_t freq) { c->base_us = 0; c->counter0 = 0; c->freq = freq ? freq : 1; c->source = CLOCK_NONE; c->sets = 0; }
int caldera_clock_set(caldera_clock *c, int64_t unix_us, uint64_t counter, int source) {
    if (unix_us < CLOCK_MIN_PLAUSIBLE * 1000000LL || unix_us > CLOCK_MAX_PLAUSIBLE * 1000000LL) return 0;
    c->base_us = unix_us; c->counter0 = counter; c->source = source; ++c->sets;
    return 1;
}
int64_t caldera_clock_now_us(const caldera_clock *c, uint64_t counter) {
    if (c->source == CLOCK_NONE) return 0;
    uint64_t d = counter - c->counter0;                              /* unsigned: a counter before the anchor would wrap, which callers do not do */
    uint64_t secs = d / c->freq, rem = d % c->freq;                  /* split so the multiplication cannot overflow for years of uptime */
    return c->base_us + (int64_t)(secs * 1000000ULL + rem * 1000000ULL / c->freq);
}
