#ifndef CALDERA_SMODEL_H
#define CALDERA_SMODEL_H
#include <stdint.h>
#include "guilist.h"
/* The settings app's model: which page is shown, the time-zone list with its type-to-filter box, and the text formatting for offsets and uptimes. Pure code (no system calls). */
#define SM_ZONES 128
#define SM_ZONE_NAME 48
#define SM_FILTER 24
enum { SM_PAGE_TIME = 0, SM_PAGE_NETWORK = 1, SM_PAGE_ABOUT = 2, SM_PAGES = 3 };
typedef struct {
    int page;
    char zone[SM_ZONES][SM_ZONE_NAME]; int nz;            /* every zone installed, sorted ignoring case */
    int shown[SM_ZONES]; int nshown;                       /* indexes into zone[] that match the filter */
    char filter[SM_FILTER]; int flen;
    gl_t list;                                             /* over the shown zones */
} sm_t;
void sm_init(sm_t *m, int rows, int row_h, int y0);
int sm_add_zone(sm_t *m, const char *name);                /* 1 if added (non-empty, fits, room left, not a duplicate) */
void sm_sort_zones(sm_t *m, const char *select);           /* sort, rebuild the filtered view, select `select` if shown else the first */
int sm_filter_key(sm_t *m, int key);                       /* a letter, digit, '/', '_', '-', '+', or backspace; returns 1 if the filter changed */
void sm_filter_clear(sm_t *m);
const char *sm_selected_zone(const sm_t *m);               /* 0 if nothing is shown */
void sm_set_page(sm_t *m, int page);                       /* clamped */
void sm_next_page(sm_t *m, int delta);                     /* wraps */
void sm_fmt_offset(int32_t utoff_seconds, char out[12]);   /* "UTC+05:30", "UTC-08:00", "UTC" */
void sm_fmt_uptime(uint64_t ms, char out[24]);             /* "45 s", "12 min 03 s", "1 h 02 min", "3 d 04 h" (the two largest units) */
#endif
