#ifndef CALDERA_TZ_H
#define CALDERA_TZ_H
#include <stddef.h>
#include <stdint.h>
/* Time zones. Reads TZif files (RFC 8536, versions 1 to 4: the tz database's compiled format, fat or slim) and evaluates their POSIX TZ footer string
 * (RFC 9636) for times after the last transition, so rules like "second Sunday of March" keep working after 2037. Pure and freestanding: the blob is
 * validated completely (a hostile or corrupt file is refused, never trusted), nothing is allocated, and the tables are fixed-size.
 * Checked against Python's zoneinfo (an independent implementation) on many zones, every transition boundary, and synthetic footer-only zones. */
#define TZ_MAX_TRANSITIONS 400
#define TZ_MAX_TYPES 64
#define TZ_ABBR_MAX 8
#define TZ_FILE_MAX 16384                      /* larger blobs are refused */
enum { TZ_OK = 0, TZ_E_FORMAT = -1, TZ_E_TOOBIG = -2, TZ_E_VERSION = -3, TZ_E_POSIX = -4 };
typedef struct { int32_t utoff; uint8_t isdst; char abbr[TZ_ABBR_MAX]; } caldera_tz_type;
typedef struct { uint8_t kind; int month, week, day; int32_t time; } caldera_tz_rule;        /* kind: 'M' month.week.day, 'J' julian 1-365 (no Feb 29), 'N' zero-based day of year (counts Feb 29) */
typedef struct {
    int32_t std_utoff, dst_utoff;                                                              /* seconds EAST of UTC (the POSIX string counts west) */
    char std_abbr[TZ_ABBR_MAX], dst_abbr[TZ_ABBR_MAX];
    int has_dst; caldera_tz_rule start, end;
} caldera_tz_posix;
typedef struct {
    int loaded; unsigned ntrans, ntypes;
    int64_t trans[TZ_MAX_TRANSITIONS]; uint8_t idx[TZ_MAX_TRANSITIONS];
    caldera_tz_type types[TZ_MAX_TYPES];
    int has_footer; caldera_tz_posix footer;
} caldera_tz;
void caldera_tz_set_utc(caldera_tz *tz);
int caldera_tz_load(caldera_tz *tz, const uint8_t *data, size_t len);                          /* TZ_OK or a TZ_E_*; on failure *tz is UTC */
int caldera_tz_parse_posix(const char *s, size_t n, caldera_tz_posix *out);                    /* "EST5EDT,M3.2.0,M11.1.0": TZ_OK or TZ_E_POSIX */
/* The offset (seconds east of UTC), DST flag and abbreviation in force at a UTC (Unix) second. Always succeeds. */
void caldera_tz_at(const caldera_tz *tz, int64_t unix_s, int *utoff, int *isdst, char abbr[TZ_ABBR_MAX]);
/* The UTC second for a local wall-clock second (seconds since 1970 as if local time were UTC). In a repeated hour (clocks went back) the earlier instant;
 * in a skipped hour (clocks went forward) the offset from before the change is used. Same convention as Python's fold=0. */
int64_t caldera_tz_local_to_unix(const caldera_tz *tz, int64_t local_s);
#endif
