#ifndef CALDERA_LEAP_H
#define CALDERA_LEAP_H
#include <stdint.h>
/* Leap seconds. UTC (and so Unix time) skips or repeats a second now and then; TAI counts seconds continuously. TAI-UTC was 10 s on 1972-01-01 and is
 * 37 s since 2017 (27 leap seconds, all insertions so far). The wall clock (clock_core.c) keeps TAI internally, so it never steps at a leap second and
 * the leap second can be shown as 23:59:60; Unix time derived from it stands still for that second (stays at 23:59:59.999999, so it never goes backwards).
 * The built-in table (kernel/leap_table.inc, generated from the tz database) ends in 2017 and says when it may become stale (CALDERA_LEAP_EXPIRES,
 * 2027-06-28). A future leap second is learned only from an AUTHENTICATED NTP reply that carries a leap indicator (see sntp.h): up to CALDERA_LEAP_DYN
 * learned events are kept. Nothing here knows about time zones. Pure integer arithmetic, host-tested against an independent Python implementation. */
#define CALDERA_LEAP_DYN 4
typedef struct { int64_t at; int offset; } caldera_leap_entry;       /* from UTC (Unix) second `at`, TAI-UTC is `offset` */
typedef struct { caldera_leap_entry dyn[CALDERA_LEAP_DYN]; unsigned ndyn; } caldera_leap_state;
void caldera_leap_init(caldera_leap_state *s);
int caldera_leap_offset_at_unix(const caldera_leap_state *s, int64_t unix_s);                 /* TAI-UTC in force at that UTC second */
int64_t caldera_leap_unix_to_tai_us(const caldera_leap_state *s, int64_t unix_us);
/* UTC (Unix microseconds) for a TAI instant. *in_leap is 1 while an inserted leap second is in progress: the result then stands at the last
 * microsecond of the second before it (the clock displays 23:59:60). */
int64_t caldera_leap_tai_to_unix_us(const caldera_leap_state *s, int64_t tai_us, int *in_leap);
int caldera_leap_expired(int64_t unix_s);                                                      /* the built-in table is past its expiry */
/* An authenticated server's leap indicator (0 none, 1 a second will be inserted, 2 deleted, 3 unsynchronised) seen at `unix_s`: schedule or cancel the
 * event for the coming UTC midnight, which must be the end of June or December. Returns 1 if the schedule changed. */
int caldera_leap_note_indicator(caldera_leap_state *s, int li, int64_t unix_s);
int caldera_leap_pending(const caldera_leap_state *s, int64_t unix_s);                         /* 0 none, +1 an insertion is scheduled at the next midnight, -1 a deletion */
#endif
