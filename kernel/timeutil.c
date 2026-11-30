#include "timeutil.h"

static int64_t floor_div(int64_t a, int64_t b) { int64_t q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }

void caldera_unix_to_datetime(int64_t t, caldera_datetime *o) {
    int64_t days = floor_div(t, 86400), rem = t - days * 86400;
    o->hour = (int)(rem / 3600); o->minute = (int)(rem % 3600 / 60); o->second = (int)(rem % 60);
    int64_t w = (days + 4) % 7; if (w < 0) w += 7; o->weekday = (int)w;                 /* 1970-01-01 was a Thursday */
    int64_t z = days + 719468;                                                           /* Howard Hinnant's civil_from_days */
    int64_t era = floor_div(z, 146097); int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    o->year = (int)(y + (m <= 2)); o->month = (int)m; o->day = (int)d;
}
int64_t caldera_datetime_to_unix(const caldera_datetime *d) {
    int64_t y = d->year - (d->month <= 2), era = floor_div(y, 400), yoe = y - era * 400;
    int64_t doy = (153 * (d->month + (d->month > 2 ? -3 : 9)) + 2) / 5 + d->day - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + doe - 719468;
    return days * 86400 + d->hour * 3600 + d->minute * 60 + d->second;
}
int caldera_datetime_valid(const caldera_datetime *d) {
    static const int dim[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (d->month < 1 || d->month > 12 || d->day < 1 || d->hour < 0 || d->hour > 23 || d->minute < 0 || d->minute > 59 || d->second < 0 || d->second > 59) return 0;
    int leap = (d->year % 4 == 0 && d->year % 100 != 0) || d->year % 400 == 0;
    return d->day <= dim[d->month - 1] + (d->month == 2 && leap);
}
const char *caldera_weekday_name(int w) { static const char *n[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" }; return n[w < 0 || w > 6 ? 0 : w]; }
const char *caldera_month_name(int m) { static const char *n[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" }; return n[m < 1 || m > 12 ? 0 : m - 1]; }
static char *put2(char *p, int v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); return p; }
void caldera_format_iso(int64_t t, char out[20]) {
    caldera_datetime d; caldera_unix_to_datetime(t, &d); char *p = out; int y = d.year < 0 ? 0 : d.year > 9999 ? 9999 : d.year;
    p = put2(p, y / 100); p = put2(p, y % 100); *p++ = '-'; p = put2(p, d.month); *p++ = '-'; p = put2(p, d.day); *p++ = ' ';
    p = put2(p, d.hour); *p++ = ':'; p = put2(p, d.minute); *p++ = ':'; p = put2(p, d.second); *p = 0;
}
void caldera_format_bar(int64_t t, char out[20]) {
    caldera_datetime d; caldera_unix_to_datetime(t, &d); char *p = out;
    for (const char *s = caldera_weekday_name(d.weekday); *s; ++s) *p++ = *s; *p++ = ' ';
    for (const char *s = caldera_month_name(d.month); *s; ++s) *p++ = *s; *p++ = ' ';
    p = put2(p, d.day); *p++ = ' '; *p++ = ' '; p = put2(p, d.hour); *p++ = ':'; p = put2(p, d.minute); *p = 0;
}
