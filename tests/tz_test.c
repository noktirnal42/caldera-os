#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/tz.h"

static caldera_tz zones[128]; static char names[128][64]; static int nz;
static size_t read_file(const char *path, uint8_t *buf, size_t cap) { FILE *f = fopen(path, "rb"); if (!f) return 0; size_t n = fread(buf, 1, cap, f); fclose(f); return n; }
static caldera_tz *get(const char *name, const char *dir) {
    for (int i = 0; i < nz; ++i) if (!strcmp(names[i], name)) return &zones[i];
    char flat[160], path[400]; size_t k = 0; for (const char *p = name; *p && k < 150; ++p) flat[k++] = *p == '/' ? '_' : *p; flat[k] = 0;
    snprintf(path, sizeof path, "%s/%s.tzif", dir, flat);
    static uint8_t buf[TZ_FILE_MAX + 1]; size_t n = read_file(path, buf, sizeof buf); assert(n > 0 && n <= TZ_FILE_MAX);
    assert(nz < 128); int rc = caldera_tz_load(&zones[nz], buf, n); if (rc != TZ_OK) { fprintf(stderr, "load %s: %d\n", name, rc); exit(1); }
    snprintf(names[nz], sizeof names[nz], "%s", name); return &zones[nz++];
}
static uint8_t blob[TZ_FILE_MAX];
int main(int argc, char **argv) {
    assert(argc == 2);
    char vec[400]; snprintf(vec, sizeof vec, "%s/vectors.txt", argv[1]);
    FILE *f = fopen(vec, "r"); assert(f);
    char line[256]; long tz_n = 0, loc_n = 0;
    while (fgets(line, sizeof line, f)) {
        char *t[8]; int nt = 0; for (char *p = strtok(line, " \n"); p && nt < 8; p = strtok(0, " \n")) t[nt++] = p;
        if (nt < 4) continue;
        const caldera_tz *z = get(t[1], argv[1]);
        if (!strcmp(t[0], "tz")) {
            int64_t u = atoll(t[2]); int off, dst; char ab[TZ_ABBR_MAX]; caldera_tz_at(z, u, &off, &dst, ab);
            if (off != atoi(t[3]) || dst != atoi(t[4]) || strcmp(ab, t[5])) { fprintf(stderr, "%s at %lld: got %d/%d/%s want %s/%s/%s\n", t[1], (long long)u, off, dst, ab, t[3], t[4], t[5]); return 1; }
            ++tz_n;
        } else if (!strcmp(t[0], "loc")) {
            int64_t l = atoll(t[2]), want = atoll(t[3]), got = caldera_tz_local_to_unix(z, l);
            if (got != want) { fprintf(stderr, "%s local %lld: got %lld want %lld\n", t[1], (long long)l, (long long)got, (long long)want); return 1; }
            ++loc_n;
        }
    }
    fclose(f);
    assert(tz_n > 100000 && loc_n > 50000);

    /* ---- UTC and the default state ---- */
    { caldera_tz u; caldera_tz_set_utc(&u); int off, dst; char ab[TZ_ABBR_MAX]; caldera_tz_at(&u, 1796049432, &off, &dst, ab); assert(off == 0 && !dst && !strcmp(ab, "UTC")); assert(caldera_tz_local_to_unix(&u, 12345) == 12345);
      caldera_tz z; memset(&z, 0, sizeof z); caldera_tz_at(&z, 5, &off, &dst, ab); assert(off == 0 && !strcmp(ab, "UTC")); }                       /* an unloaded zone is UTC too */

    /* ---- the plain day-of-year rule form (n is zero-based and counts Feb 29): instants worked out by hand with Python's calendar, not its zoneinfo ---- */
    { caldera_tz z; caldera_tz_set_utc(&z); z.has_footer = 1; assert(caldera_tz_parse_posix("AAA5BBB,59,300/3", 16, &z.footer) == TZ_OK);
      static const struct { int64_t start, end; } yr[] = { { 1677654000LL, 1698476400LL }, { 1709190000LL, 1730012400LL }, { 1803884400LL, 1824706800LL } };      /* 2023, 2024 (leap), 2027 */
      for (int i = 0; i < 3; ++i) { int off, dst; char ab[TZ_ABBR_MAX];
          caldera_tz_at(&z, yr[i].start - 1, &off, &dst, ab); assert(!dst && off == -18000 && !strcmp(ab, "AAA")); caldera_tz_at(&z, yr[i].start, &off, &dst, ab); assert(dst && off == -14400 && !strcmp(ab, "BBB"));
          caldera_tz_at(&z, yr[i].end - 1, &off, &dst, ab); assert(dst); caldera_tz_at(&z, yr[i].end, &off, &dst, ab); assert(!dst); }
      assert(caldera_tz_parse_posix("AAA5BBB,365,200", 15, &z.footer) == TZ_OK);                                                                                   /* day 365: Dec 31 in a leap year, Jan 1 of next year otherwise */
      int off, dst; char ab[TZ_ABBR_MAX]; caldera_tz_at(&z, 1735628400LL - 1, &off, &dst, ab); assert(!dst); caldera_tz_at(&z, 1735628400LL, &off, &dst, ab); assert(dst);   /* 2024-12-31 07:00Z */
      caldera_tz_at(&z, 1704092400LL - 1, &off, &dst, ab); assert(!dst); caldera_tz_at(&z, 1704092400LL, &off, &dst, ab); assert(dst); }                          /* 2024-01-01 07:00Z: day 365 of 2023 */

    /* ---- POSIX strings: what is accepted and what is not ---- */
    { caldera_tz_posix p; const char *good[] = { "EST5EDT", "EST5", "UTC0", "<+03>-3", "<-0330>3:30<-0230>,M3.2.0,M11.1.0", "CET-1CEST,M3.5.0,M10.5.0/3", "AAA5BBB,J1,J365", "AAA5BBB,0,365/167", "AAA5BBB,0/-167,365",
                                              "<+1245>-12:45<+1345>,M9.5.0/2:45,M4.1.0/3:45", "AAA24", "AAA-24" };
      for (unsigned i = 0; i < sizeof good / sizeof good[0]; ++i) assert(caldera_tz_parse_posix(good[i], strlen(good[i]), &p) == TZ_OK);
      const char *bad[] = { "", "E5", "EST", "EST5EDT,M3.2.0", "EST5EDT,M3.2.0,", "EST5EDT,M13.1.0,M11.1.0", "EST5EDT,M0.1.0,M11.1.0", "EST5EDT,M3.0.0,M11.1.0", "EST5EDT,M3.6.0,M11.1.0", "EST5EDT,M3.2.7,M11.1.0",
                            "EST5EDT,J0,J365", "ES5", "EST5ED,M3.2.0,M11.1.0", "<ES>5", "EST5EDT,J366,J10", "EST5EDT,366,J10", "EST5EDT,M3.2.0/168,M11.1.0", "EST5EDT,M3.2.0,M11.1.0,", "EST5EDT,M3.2.0,M11.1.0x", "EST25", "EST5:60", "EST5:30:60", "<EST5", "<E T>5",
                            "ESTTTTTTTTTTTT5", "EST5EDT6:00:00:00,M3.2.0,M11.1.0", "EST+", "5EST", "EST5,M3.2.0,M11.1.0" };
      for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) { if (caldera_tz_parse_posix(bad[i], strlen(bad[i]), &p) == TZ_OK) { fprintf(stderr, "accepted bad footer '%s'\n", bad[i]); return 1; } }
      assert(caldera_tz_parse_posix("EST5EDT", 7, &p) == TZ_OK && p.has_dst && p.std_utoff == -18000 && p.dst_utoff == -14400 && p.start.kind == 'M' && p.start.month == 3 && p.end.month == 11);   /* default (US) rules */
      char longs[200]; memset(longs, 'A', sizeof longs); assert(caldera_tz_parse_posix(longs, sizeof longs, &p) == TZ_E_POSIX); }

    /* ---- hostile TZif files: refused, never a crash or an out-of-range read (ASan/UBSan watch) ---- */
    { size_t n = read_file("build/tests/zoneinfo/America_New_York.tzif", blob, sizeof blob); assert(n > 500);
      caldera_tz z; assert(caldera_tz_load(&z, blob, n) == TZ_OK && z.ntrans > 100 && z.has_footer);
      for (size_t cut = 0; cut < n; cut += (cut < 120 ? 1 : 13)) { uint8_t *copy = malloc(cut ? cut : 1); memcpy(copy, blob, cut); (void)caldera_tz_load(&z, copy, cut); free(copy); }        /* every truncation */
      srand(3); long rejected = 0, accepted = 0;
      for (int it = 0; it < 300000; ++it) {                                                                                                                       /* random corruption of the real file */
          uint8_t *copy = malloc(n); memcpy(copy, blob, n); int flips = 1 + rand() % 6; for (int k = 0; k < flips; ++k) copy[rand() % (it % 3 ? n : 140)] = (uint8_t)rand();
          int rc = caldera_tz_load(&z, copy, n); if (rc == TZ_OK) { ++accepted; int off, dst; char ab[TZ_ABBR_MAX]; caldera_tz_at(&z, (int64_t)rand() * 3000, &off, &dst, ab); assert(strlen(ab) < TZ_ABBR_MAX); (void)caldera_tz_local_to_unix(&z, (int64_t)rand() * 3000); } else { ++rejected; int off, dst; char ab[8]; caldera_tz_at(&z, 99, &off, &dst, ab); assert(off == 0 && !strcmp(ab, "UTC")); }     /* a refused file leaves UTC */
          free(copy);
      }
      assert(rejected > 1000 && accepted > 1000);
      uint8_t huge[TZ_FILE_MAX + 100]; memset(huge, 0, sizeof huge); assert(caldera_tz_load(&z, huge, sizeof huge) == TZ_E_TOOBIG && caldera_tz_load(&z, 0, 10) == TZ_E_TOOBIG);
      memcpy(huge, blob, 44); assert(caldera_tz_load(&z, huge, 20) == TZ_E_FORMAT);
      uint8_t v9[60]; memset(v9, 0, sizeof v9); memcpy(v9, "TZif9", 5); assert(caldera_tz_load(&z, v9, sizeof v9) == TZ_E_VERSION); memcpy(v9, "XZif2", 5); assert(caldera_tz_load(&z, v9, sizeof v9) == TZ_E_FORMAT); }
    /* specific structural refusals: transitions out of order, a type index out of range, an offset of 100 hours, an abbreviation that is not terminated */
    { size_t n = read_file("build/tests/zoneinfo/Europe_Berlin.tzif", blob, sizeof blob); caldera_tz z; assert(n && caldera_tz_load(&z, blob, n) == TZ_OK);
      uint32_t v1 = (uint32_t)blob[32] << 24 | blob[33] << 16 | blob[34] << 8 | blob[35];  (void)v1;
      /* find the 64-bit block header by scanning for the second "TZif" */
      size_t h2 = 4; while (h2 + 4 < n && memcmp(blob + h2, "TZif", 4)) ++h2; assert(h2 + 44 < n);
      uint32_t timecnt = (uint32_t)blob[h2 + 32] << 24 | blob[h2 + 33] << 16 | blob[h2 + 34] << 8 | blob[h2 + 35], typecnt = (uint32_t)blob[h2 + 36] << 24 | blob[h2 + 37] << 16 | blob[h2 + 38] << 8 | blob[h2 + 39];
      uint8_t *times = blob + h2 + 44, *idx = times + timecnt * 8, *types = idx + timecnt; assert(timecnt > 5 && typecnt > 1);
      uint8_t save[16];
      memcpy(save, times + 8 * 3, 8); memcpy(times + 8 * 3, times + 8 * 2, 8); assert(caldera_tz_load(&z, blob, n) == TZ_E_FORMAT); memcpy(times + 8 * 3, save, 8);          /* a repeated transition time */
      save[0] = idx[2]; idx[2] = (uint8_t)typecnt; assert(caldera_tz_load(&z, blob, n) == TZ_E_FORMAT); idx[2] = save[0];
      memcpy(save, types, 4); types[0] = 0x00; types[1] = 0x1F; types[2] = 0x00; types[3] = 0x00; assert(caldera_tz_load(&z, blob, n) == TZ_E_FORMAT); memcpy(types, save, 4);       /* an offset of 2,031,616 s */
      save[0] = types[4]; types[4] = 2; assert(caldera_tz_load(&z, blob, n) == TZ_E_FORMAT); types[4] = save[0];                                                                  /* isdst 2 */
      { uint32_t charcnt = (uint32_t)blob[h2 + 40] << 24 | blob[h2 + 41] << 16 | blob[h2 + 42] << 8 | blob[h2 + 43]; uint8_t *chars = types + typecnt * 6; assert(chars[charcnt - 1] == 0);
        chars[charcnt - 1] = 'X'; assert(caldera_tz_load(&z, blob, n) == TZ_E_FORMAT); chars[charcnt - 1] = 0; }                                                              /* an abbreviation with no terminator */
      assert(caldera_tz_load(&z, blob, n) == TZ_OK); }
    printf("time zones: %ld offsets and %ld local-to-UTC conversions across %d zones agree with Python's zoneinfo; hostile files refused\n", tz_n, loc_n, nz);
    return 0;
}
