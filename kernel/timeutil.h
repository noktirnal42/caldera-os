#ifndef CALDERA_TIMEUTIL_H
#define CALDERA_TIMEUTIL_H
#include <stdint.h>
/* Calendar arithmetic for the clock and the desktop: seconds since 1970-01-01 UTC <-> civil date and time (proleptic Gregorian, no leap seconds,
 * UTC only: time zones are not implemented). Pure and freestanding; checked against Python's datetime in tests/timeutil_test.c. */
typedef struct { int year, month, day, hour, minute, second, weekday; } caldera_datetime;   /* month 1-12, day 1-31, weekday 0 = Sunday */
void caldera_unix_to_datetime(int64_t unix_seconds, caldera_datetime *out);
int64_t caldera_datetime_to_unix(const caldera_datetime *d);       /* the fields are taken as they are; callers validate with caldera_datetime_valid */
int caldera_datetime_valid(const caldera_datetime *d);
const char *caldera_weekday_name(int weekday);                       /* "Sun".."Sat" */
const char *caldera_month_name(int month);                           /* "Jan".."Dec" */
/* "2026-11-30 14:37:12" (19 characters + NUL) */
void caldera_format_iso(int64_t unix_seconds, char out[20]);
/* "Mon Nov 30  14:37" for the desktop's top bar (up to 17 characters + NUL) */
void caldera_format_bar(int64_t unix_seconds, char out[20]);
#endif
