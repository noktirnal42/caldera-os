#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../user/smodel.h"
static sm_t m;
int main(void) {
    /* offsets and uptimes against snprintf (an independent formatter) over a wide range */
    for (long off = -14 * 3600; off <= 14 * 3600 + 1800; off += 900) {
        char want[16], got[12]; long a = off < 0 ? -off : off;
        if (off == 0) strcpy(want, "UTC"); else snprintf(want, sizeof want, "UTC%c%02ld:%02ld", off < 0 ? '-' : '+', a / 3600, a % 3600 / 60);
        sm_fmt_offset((int32_t)off, got); assert(!strcmp(got, want));
    }
    { char g[12]; sm_fmt_offset(-1, g); assert(!strcmp(g, "UTC-00:00")); sm_fmt_offset(19800, g); assert(!strcmp(g, "UTC+05:30")); sm_fmt_offset(-2147483647 - 1, g); assert(!strcmp(g, "UTC-99:59")); sm_fmt_offset(2147483647, g); assert(!strcmp(g, "UTC+99:59")); sm_fmt_offset(99 * 3600 + 59 * 60, g); assert(!strcmp(g, "UTC+99:59")); }
    srand(4);
    for (int i = 0; i < 20000; ++i) {
        uint64_t ms = (uint64_t)(rand() % 5) == 0 ? (uint64_t)rand() * 1000ull * 50 : (uint64_t)(rand() % 100000000); char want[32], got[24];
        uint64_t s = ms / 1000, d = s / 86400, h = s % 86400 / 3600, mi = s % 3600 / 60, sc = s % 60;
        if (d) snprintf(want, sizeof want, "%llu d %02llu h", (unsigned long long)d, (unsigned long long)h);
        else if (h) snprintf(want, sizeof want, "%llu h %02llu min", (unsigned long long)h, (unsigned long long)mi);
        else if (mi) snprintf(want, sizeof want, "%llu min %02llu s", (unsigned long long)mi, (unsigned long long)sc);
        else snprintf(want, sizeof want, "%llu s", (unsigned long long)sc);
        sm_fmt_uptime(ms, got); assert(!strcmp(got, want));
    }
    { char g[24]; sm_fmt_uptime(0, g); assert(!strcmp(g, "0 s")); sm_fmt_uptime(59999, g); assert(!strcmp(g, "59 s")); sm_fmt_uptime(60000, g); assert(!strcmp(g, "1 min 00 s")); sm_fmt_uptime(3600000, g); assert(!strcmp(g, "1 h 00 min")); sm_fmt_uptime(86400000, g); assert(!strcmp(g, "1 d 00 h")); sm_fmt_uptime(~0ull, g); assert(strlen(g) < 23); }
    /* pages */
    sm_init(&m, 8, 14, 40); assert(m.page == 0); sm_set_page(&m, SM_PAGES); assert(m.page == SM_PAGES - 1); sm_set_page(&m, SM_PAGES - 1); assert(m.page == SM_PAGES - 1); sm_set_page(&m, 9); assert(m.page == SM_PAGES - 1); sm_set_page(&m, -3); assert(m.page == 0);
    sm_next_page(&m, -1); assert(m.page == SM_PAGES - 1); sm_next_page(&m, 1); assert(m.page == 0); sm_next_page(&m, 4); assert(m.page == 1); sm_next_page(&m, -7); assert(m.page == 0);
    /* zones: sorting against libc, duplicates (ignoring case), bounds */
    sm_init(&m, 8, 14, 40);
    const char *z[] = { "Europe/Paris", "UTC", "America/New_York", "asia/kolkata", "Asia/Tokyo", "Africa/Cairo", "America/Chicago", "Pacific/Auckland" };
    for (int i = 0; i < 8; ++i) assert(sm_add_zone(&m, z[i]));
    assert(!sm_add_zone(&m, "utc") && !sm_add_zone(&m, "") && !sm_add_zone(&m, "0123456789012345678901234567890123456789012345678") && m.nz == 8);
    { char n47[48], n48[49]; memset(n47, 'q', 47); n47[47] = 0; memset(n48, 'r', 48); n48[48] = 0; assert(sm_add_zone(&m, n47) && !sm_add_zone(&m, n48) && m.nz == 9); m.nz = 8; }   /* the longest name that fits is 47 characters */
    sm_sort_zones(&m, "Asia/Tokyo");
    for (int i = 1; i < m.nz; ++i) assert(strcasecmp(m.zone[i - 1], m.zone[i]) < 0);
    assert(m.nshown == 8 && !strcmp(sm_selected_zone(&m), "Asia/Tokyo") && m.list.n == 8);
    { sm_t k; sm_init(&k, 8, 14, 40); sm_add_zone(&k, "America/New_York"); sm_add_zone(&k, "Etc/GMT+10"); sm_add_zone(&k, "Etc/GMT-0"); sm_sort_zones(&k, 0);
      for (const char *c = "new_y"; *c; ++c) assert(sm_filter_key(&k, *c)); assert(k.nshown == 1); sm_filter_clear(&k);
      for (const char *c = "gmt+10"; *c; ++c) assert(sm_filter_key(&k, *c)); assert(k.nshown == 1); sm_filter_clear(&k);
      for (const char *c = "gmt-0"; *c; ++c) assert(sm_filter_key(&k, *c)); assert(k.nshown == 1); sm_filter_clear(&k);
      assert(sm_filter_key(&k, '0') && k.nshown == 2); }                                                                       /* underscore, plus, minus, digits and slash are filter characters */
    /* the filter: substring, case-insensitive, refines and backspace widens */
    assert(sm_filter_key(&m, 'a') && sm_filter_key(&m, 'm') && sm_filter_key(&m, 'e') && sm_filter_key(&m, 'r'));                      /* "amer": America/Chicago, America/New_York */
    assert(m.nshown == 2 && !strcmp(sm_selected_zone(&m), "America/Chicago") && m.list.sel == 0);
    assert(sm_filter_key(&m, 'i') && sm_filter_key(&m, 'c') && sm_filter_key(&m, 'a') && sm_filter_key(&m, '/') && sm_filter_key(&m, 'N') && m.nshown == 1 && !strcmp(sm_selected_zone(&m), "America/New_York"));
    assert(!sm_filter_key(&m, ' ') && !sm_filter_key(&m, '?') && !sm_filter_key(&m, 0x101) && !sm_filter_key(&m, 0) && m.flen == 9);
    assert(sm_filter_key(&m, 'x') && m.nshown == 0 && !sm_selected_zone(&m) && m.list.sel == -1);                                          /* nothing matches */
    assert(sm_filter_key(&m, 8) && m.nshown == 1 && sm_filter_key(&m, 127) && sm_filter_key(&m, 8) && sm_filter_key(&m, 8) && sm_filter_key(&m, 8) && sm_filter_key(&m, 8) && m.nshown == 2);   /* back to "amer" */
    while (sm_filter_key(&m, 8)) {} assert(m.flen == 0 && m.nshown == 8 && !sm_filter_key(&m, 8));
    for (int i = 0; i < 40; ++i) sm_filter_key(&m, 'a'); assert(m.flen == SM_FILTER - 1);                                                   /* bounded */
    sm_filter_clear(&m); assert(m.flen == 0 && m.nshown == 8);
    sm_filter_key(&m, 'u'); sm_filter_key(&m, 't'); assert(!strcmp(sm_selected_zone(&m), "UTC") || m.nshown >= 1);
    sm_filter_clear(&m); assert(!strcmp(sm_selected_zone(&m), "UTC") && m.list.sel >= 0);                                                  /* clearing keeps the selected zone selected */
    sm_filter_key(&m, '-'); assert(m.nshown == 0); sm_filter_clear(&m); assert(m.nshown == 8 && sm_selected_zone(&m));
    { int more = 0; sm_init(&m, 8, 14, 40); for (int i = 0; i < SM_ZONES + 5; ++i) { char n[16]; snprintf(n, sizeof n, "Z/%03d", i); more += sm_add_zone(&m, n); } assert(more == SM_ZONES && m.nz == SM_ZONES); sm_sort_zones(&m, 0); assert(m.nshown == SM_ZONES); }
    { sm_init(&m, 8, 14, 40); assert(!sm_selected_zone(&m)); sm_sort_zones(&m, 0); assert(!sm_selected_zone(&m) && m.nshown == 0); sm_filter_key(&m, 'a'); sm_filter_clear(&m); }
    puts("settings model tests passed");
    return 0;
}
