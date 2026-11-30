#include "leap.h"

static const caldera_leap_entry builtin[] = {
#include "leap_table.inc"
};
#define NBUILTIN (sizeof builtin / sizeof builtin[0])
#define BASE_OFFSET 10                                   /* TAI-UTC from 1972-01-01 until the first leap second */

static unsigned count(const caldera_leap_state *s) { return (unsigned)NBUILTIN + s->ndyn; }
static const caldera_leap_entry *entry(const caldera_leap_state *s, unsigned i) { return i < NBUILTIN ? &builtin[i] : &s->dyn[i - NBUILTIN]; }
static int prev_offset(const caldera_leap_state *s, unsigned i) { return i ? entry(s, i - 1)->offset : BASE_OFFSET; }
static int64_t floor_div(int64_t a, int64_t b) { int64_t q = a / b; return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q; }

void caldera_leap_init(caldera_leap_state *s) { s->ndyn = 0; for (unsigned i = 0; i < CALDERA_LEAP_DYN; ++i) { s->dyn[i].at = 0; s->dyn[i].offset = 0; } }

int caldera_leap_offset_at_unix(const caldera_leap_state *s, int64_t u) {
    int off = BASE_OFFSET;
    for (unsigned i = 0; i < count(s); ++i) { if (entry(s, i)->at <= u) off = entry(s, i)->offset; else break; }
    return off;
}
int64_t caldera_leap_unix_to_tai_us(const caldera_leap_state *s, int64_t unix_us) {
    return unix_us + (int64_t)caldera_leap_offset_at_unix(s, floor_div(unix_us, 1000000)) * 1000000;
}
int64_t caldera_leap_tai_to_unix_us(const caldera_leap_state *s, int64_t tai_us, int *in_leap) {
    int64_t T = floor_div(tai_us, 1000000), frac = tai_us - T * 1000000;
    if (in_leap) *in_leap = 0;
    for (unsigned k = count(s); k-- > 0;) {
        const caldera_leap_entry *e = entry(s, k); int p = prev_offset(s, k), o = e->offset;
        int64_t start = e->at + (p < o ? p : o);                  /* an insertion begins at U+p; a deletion's skipped second at U+o */
        if (T < start) continue;
        if (o > p && T < e->at + o) { if (in_leap) *in_leap = 1; return (e->at - 1) * 1000000 + 999999; }     /* inside the inserted second: UTC stands still */
        return (T - o) * 1000000 + frac;
    }
    return (T - BASE_OFFSET) * 1000000 + frac;
}
int caldera_leap_expired(int64_t unix_s) { return unix_s >= CALDERA_LEAP_EXPIRES; }

static int64_t next_midnight(int64_t u) { return (floor_div(u, 86400) + 1) * 86400; }
static int month_end_midnight(int64_t at) {                       /* is `at` the 1st of January or July? (the day before is the last of Dec/Jun) */
    int64_t days = floor_div(at, 86400); int64_t z = days + 719468, era = floor_div(z, 146097), doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    return d == 1 && (m == 1 || m == 7);
}
int caldera_leap_pending(const caldera_leap_state *s, int64_t u) {
    int64_t at = next_midnight(u);
    for (unsigned i = NBUILTIN; i < count(s); ++i) if (entry(s, i)->at == at) return entry(s, i)->offset > prev_offset(s, i) ? 1 : -1;
    return 0;
}
int caldera_leap_note_indicator(caldera_leap_state *s, int li, int64_t u) {
    int64_t at = next_midnight(u);
    int pending = caldera_leap_pending(s, u);
    if (li == 0) {                                                 /* the server no longer announces it: drop a scheduled event that has not happened */
        if (!pending) return 0;
        for (unsigned i = 0; i < s->ndyn; ++i) if (s->dyn[i].at == at) { for (unsigned j = i + 1; j < s->ndyn; ++j) s->dyn[j - 1] = s->dyn[j]; --s->ndyn; return 1; }
        return 0;
    }
    if (li != 1 && li != 2) return 0;                              /* 3: the server's clock is unsynchronised, nothing to learn */
    int want = li == 1 ? 1 : -1;
    if (!month_end_midnight(at)) return 0;                         /* leap seconds only happen at the end of June and December */
    if (pending == want) return 0;
    for (unsigned i = 0; i < count(s); ++i) if (entry(s, i)->at == at && i < NBUILTIN) return 0;      /* the built-in table already has this midnight */
    if (pending) { for (unsigned i = 0; i < s->ndyn; ++i) if (s->dyn[i].at == at) { for (unsigned j = i + 1; j < s->ndyn; ++j) s->dyn[j - 1] = s->dyn[j]; --s->ndyn; break; } }
    if (s->ndyn >= CALDERA_LEAP_DYN) return 0;
    int before = caldera_leap_offset_at_unix(s, at - 1);
    s->dyn[s->ndyn].at = at; s->dyn[s->ndyn].offset = before + want; ++s->ndyn;
    return 1;
}
