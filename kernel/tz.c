#include "tz.h"

static void zero(void *p, size_t n) { unsigned char *b = p; while (n--) *b++ = 0; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int64_t be64(const uint8_t *p) { return (int64_t)((uint64_t)be32(p) << 32 | be32(p + 4)); }
static int64_t floor_div(int64_t a, int64_t b) { int64_t q = a / b; return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q; }

void caldera_tz_set_utc(caldera_tz *tz) {
    zero(tz, sizeof *tz); tz->loaded = 1; tz->ntypes = 1; tz->types[0].abbr[0] = 'U'; tz->types[0].abbr[1] = 'T'; tz->types[0].abbr[2] = 'C';
}

/* ---- calendar helpers (proleptic Gregorian) ---- */
static int is_leap(int64_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int64_t days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2; int64_t era = floor_div(y, 400), yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static int64_t year_of_days(int64_t days) {
    int64_t z = days + 719468, era = floor_div(z, 146097), doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153, m = mp < 10 ? mp + 3 : mp - 9;
    return y + (m <= 2);
}
static int month_days(int64_t y, int m) { static const int d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }; return m == 2 && is_leap(y) ? 29 : d[m - 1]; }

/* ---- POSIX TZ strings ---- */
typedef struct { const char *p, *end; } cur_t;
static int peek(const cur_t *c) { return c->p < c->end ? (unsigned char)*c->p : -1; }
static int is_alpha(int ch) { return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z'); }
static int is_digit(int ch) { return ch >= '0' && ch <= '9'; }
static int parse_name(cur_t *c, char out[TZ_ABBR_MAX]) {
    unsigned n = 0;
    if (peek(c) == '<') {
        ++c->p;
        while (peek(c) != '>') { int ch = peek(c); if (ch < 0 || !(is_alpha(ch) || is_digit(ch) || ch == '+' || ch == '-') || n + 1 >= TZ_ABBR_MAX) return 0; out[n++] = (char)ch; ++c->p; }
        ++c->p;
    } else {
        while (is_alpha(peek(c))) { if (n + 1 >= TZ_ABBR_MAX) return 0; out[n++] = (char)peek(c); ++c->p; }
    }
    out[n] = 0;
    return n >= 3;
}
static int parse_num(cur_t *c, int maxdigits, int *out) {
    int n = 0, v = 0; while (is_digit(peek(c)) && n < maxdigits) { v = v * 10 + (peek(c) - '0'); ++c->p; ++n; }
    if (!n) return 0;
    *out = v; return 1;
}
/* [+-]hh[:mm[:ss]] -> seconds (sign applied); limits: hours up to `maxh` */
static int parse_hms(cur_t *c, int maxh, int32_t *out) {
    int sign = 1, h = 0, m = 0, s = 0;
    if (peek(c) == '+') ++c->p; else if (peek(c) == '-') { sign = -1; ++c->p; }
    if (!parse_num(c, 3, &h) || h > maxh) return 0;
    if (peek(c) == ':') { ++c->p; if (!parse_num(c, 2, &m) || m > 59) return 0; if (peek(c) == ':') { ++c->p; if (!parse_num(c, 2, &s) || s > 59) return 0; } }
    *out = sign * (h * 3600 + m * 60 + s); return 1;
}
static int parse_rule(cur_t *c, caldera_tz_rule *r) {
    int v;
    if (peek(c) == 'M') {
        ++c->p; r->kind = 'M';
        if (!parse_num(c, 2, &r->month) || r->month < 1 || r->month > 12 || peek(c) != '.') return 0; ++c->p;
        if (!parse_num(c, 1, &r->week) || r->week < 1 || r->week > 5 || peek(c) != '.') return 0; ++c->p;
        if (!parse_num(c, 1, &r->day) || r->day > 6) return 0;
    } else if (peek(c) == 'J') {
        ++c->p; r->kind = 'J'; if (!parse_num(c, 3, &v) || v < 1 || v > 365) return 0; r->day = v;
    } else {
        r->kind = 'N'; if (!parse_num(c, 3, &v) || v > 365) return 0; r->day = v;
    }
    r->time = 7200;
    if (peek(c) == '/') { ++c->p; if (!parse_hms(c, 167, &r->time)) return 0; }
    return 1;
}
int caldera_tz_parse_posix(const char *s, size_t n, caldera_tz_posix *out) {
    cur_t c = { s, s + n }; zero(out, sizeof *out); int32_t off;
    if (n == 0 || n > 120) return TZ_E_POSIX;
    if (!parse_name(&c, out->std_abbr) || !parse_hms(&c, 24, &off)) return TZ_E_POSIX;
    out->std_utoff = -off;
    if (c.p == c.end) { out->dst_utoff = out->std_utoff; return TZ_OK; }
    if (!parse_name(&c, out->dst_abbr)) return TZ_E_POSIX;
    out->has_dst = 1; out->dst_utoff = out->std_utoff + 3600;
    if (peek(&c) != ',' && c.p < c.end) { if (!parse_hms(&c, 24, &off)) return TZ_E_POSIX; out->dst_utoff = -off; }
    if (c.p == c.end) {                                                                       /* no rule: the US rules, as the C libraries do */
        out->start = (caldera_tz_rule){ 'M', 3, 2, 0, 7200 }; out->end = (caldera_tz_rule){ 'M', 11, 1, 0, 7200 }; return TZ_OK;
    }
    if (peek(&c) != ',') return TZ_E_POSIX; ++c.p;
    if (!parse_rule(&c, &out->start) || peek(&c) != ',') return TZ_E_POSIX; ++c.p;
    if (!parse_rule(&c, &out->end) || c.p != c.end) return TZ_E_POSIX;
    return TZ_OK;
}
/* the local midnight (days since 1970) on which the rule falls in year y, plus its time of day, as seconds since 1970 of the local wall clock */
static int64_t rule_local(const caldera_tz_rule *r, int64_t y) {
    int64_t day;
    if (r->kind == 'M') {
        int64_t first = days_from_civil(y, r->month, 1); int wd = (int)(((first % 7) + 11) % 7);              /* 1970-01-01 was a Thursday (4); wd: 0 = Sunday */
        int d = 1 + ((r->day - wd) % 7 + 7) % 7 + 7 * (r->week - 1);
        while (d > month_days(y, r->month)) d -= 7;
        day = first + d - 1;
    } else if (r->kind == 'J') {
        day = days_from_civil(y, 1, 1) + r->day - 1; if (is_leap(y) && r->day >= 60) ++day;                  /* Feb 29 is never counted */
    } else day = days_from_civil(y, 1, 1) + r->day;
    return day * 86400 + r->time;
}
static void posix_at(const caldera_tz_posix *p, int64_t t, int *utoff, int *isdst, char abbr[TZ_ABBR_MAX]) {
    int dst = 0;
    if (p->has_dst) {
        int64_t y0 = year_of_days(floor_div(t + p->std_utoff, 86400)), ev[6]; int to_dst[6], n = 0;
        for (int64_t y = y0 - 1; y <= y0 + 1; ++y) {
            ev[n] = rule_local(&p->start, y) - p->std_utoff; to_dst[n++] = 1;                                 /* DST starts at the rule's time on the standard clock... */
            ev[n] = rule_local(&p->end, y) - p->dst_utoff; to_dst[n++] = 0;                                   /* ...and ends at its time on the daylight clock */
        }
        for (int i = 1; i < 6; ++i) { int64_t e = ev[i]; int d = to_dst[i], j = i - 1; while (j >= 0 && ev[j] > e) { ev[j + 1] = ev[j]; to_dst[j + 1] = to_dst[j]; --j; } ev[j + 1] = e; to_dst[j + 1] = d; }
        int state = to_dst[0] ? 0 : 1;                                                                        /* before the first of the six events: the opposite of what it does */
        for (int i = 0; i < 6; ++i) { if (ev[i] <= t) state = to_dst[i]; else break; }
        dst = state;
    }
    *utoff = dst ? p->dst_utoff : p->std_utoff; *isdst = dst;
    const char *a = dst ? p->dst_abbr : p->std_abbr; unsigned i = 0; for (; a[i] && i + 1 < TZ_ABBR_MAX; ++i) abbr[i] = a[i]; abbr[i] = 0;
}

/* ---- TZif ---- */
typedef struct { uint32_t isut, isstd, leap, time, type, char_; } counts_t;
static int read_header(const uint8_t *d, size_t len, size_t at, counts_t *c, int *version) {
    if (at + 44 > len || d[at] != 'T' || d[at + 1] != 'Z' || d[at + 2] != 'i' || d[at + 3] != 'f') return TZ_E_FORMAT;
    int v = d[at + 4]; if (v != 0 && (v < '2' || v > '4')) return TZ_E_VERSION;
    *version = v;
    c->isut = be32(d + at + 20); c->isstd = be32(d + at + 24); c->leap = be32(d + at + 28); c->time = be32(d + at + 32); c->type = be32(d + at + 36); c->char_ = be32(d + at + 40);
    return TZ_OK;
}
static int load_block(caldera_tz *tz, const uint8_t *d, size_t len, size_t at, const counts_t *c, int wide, size_t *end) {
    if (c->type < 1 || c->type > TZ_MAX_TYPES || c->time > TZ_MAX_TRANSITIONS) return c->time > TZ_MAX_TRANSITIONS || c->type > TZ_MAX_TYPES ? TZ_E_TOOBIG : TZ_E_FORMAT;
    if (c->char_ < 1 || c->char_ > 512 || c->isstd > c->type || c->isut > c->type || c->leap > 64) return TZ_E_FORMAT;
    size_t tsz = wide ? 8 : 4, need = (size_t)c->time * tsz + c->time + (size_t)c->type * 6 + c->char_ + (size_t)c->leap * (tsz + 4) + c->isstd + c->isut;
    if (at + need > len) return TZ_E_FORMAT;
    const uint8_t *p = d + at;
    tz->ntrans = c->time; tz->ntypes = c->type;
    for (uint32_t i = 0; i < c->time; ++i) {
        int64_t t = wide ? be64(p + i * 8) : (int64_t)(int32_t)be32(p + i * 4);
        if (i && t <= tz->trans[i - 1]) return TZ_E_FORMAT;                                                  /* strictly ascending */
        tz->trans[i] = t;
    }
    p += (size_t)c->time * tsz;
    for (uint32_t i = 0; i < c->time; ++i) { if (p[i] >= c->type) return TZ_E_FORMAT; tz->idx[i] = p[i]; }
    p += c->time;
    const uint8_t *abbr = p + (size_t)c->type * 6;
    for (uint32_t i = 0; i < c->type; ++i) {
        int32_t off = (int32_t)be32(p + i * 6); uint8_t dst = p[i * 6 + 4], ai = p[i * 6 + 5];
        if (off < -93600 || off > 93600 || dst > 1 || ai >= c->char_) return TZ_E_FORMAT;
        uint32_t n = 0; while (ai + n < c->char_ && abbr[ai + n]) ++n;
        if (ai + n >= c->char_ || n >= TZ_ABBR_MAX) return TZ_E_FORMAT;                                    /* unterminated or too long */
        tz->types[i].utoff = off; tz->types[i].isdst = dst;
        for (uint32_t k = 0; k < n; ++k) tz->types[i].abbr[k] = (char)abbr[ai + k];
        tz->types[i].abbr[n] = 0;
    }
    *end = at + need;
    return TZ_OK;
}
int caldera_tz_load(caldera_tz *tz, const uint8_t *d, size_t len) {
    int rc; counts_t c; int version; size_t end;
    caldera_tz_set_utc(tz);
    if (!d || len > TZ_FILE_MAX) return TZ_E_TOOBIG;
    if ((rc = read_header(d, len, 0, &c, &version)) != TZ_OK) return rc;
    caldera_tz tmp; zero(&tmp, sizeof tmp);
    if (version == 0) {
        if ((rc = load_block(&tmp, d, len, 44, &c, 0, &end)) != TZ_OK) return rc;
    } else {
        counts_t c1 = c; size_t skip = (size_t)c1.time * 5 + (size_t)c1.type * 6 + c1.char_ + (size_t)c1.leap * 8 + c1.isstd + c1.isut;
        if (44 + skip > len) return TZ_E_FORMAT;                                                           /* the version-1 block is skipped: 64-bit data follows */
        if ((rc = read_header(d, len, 44 + skip, &c, &version)) != TZ_OK) return rc;
        if ((rc = load_block(&tmp, d, len, 44 + skip + 44, &c, 1, &end)) != TZ_OK) return rc;
        if (end < len && d[end] == '\n') {
            size_t s = end + 1, e = s; while (e < len && d[e] != '\n') ++e;
            if (e >= len) return TZ_E_FORMAT;                                                              /* the footer must end with a newline */
            if (e > s) { if (caldera_tz_parse_posix((const char *)d + s, e - s, &tmp.footer) != TZ_OK) return TZ_E_POSIX; tmp.has_footer = 1; }
        }
    }
    tmp.loaded = 1; *tz = tmp;
    return TZ_OK;
}

void caldera_tz_at(const caldera_tz *tz, int64_t t, int *utoff, int *isdst, char abbr[TZ_ABBR_MAX]) {
    const caldera_tz_type *ty = 0;
    if (!tz->loaded || tz->ntypes == 0) { *utoff = 0; *isdst = 0; abbr[0] = 'U'; abbr[1] = 'T'; abbr[2] = 'C'; abbr[3] = 0; return; }
    if (tz->ntrans == 0 || t < tz->trans[0]) {
        if (tz->ntrans == 0 && tz->has_footer) { posix_at(&tz->footer, t, utoff, isdst, abbr); return; }
        ty = &tz->types[0];
    } else if (t >= tz->trans[tz->ntrans - 1] && tz->has_footer) { posix_at(&tz->footer, t, utoff, isdst, abbr); return; }
    else {
        unsigned lo = 0, hi = tz->ntrans;                                                                  /* the last transition at or before t */
        while (hi - lo > 1) { unsigned mid = (lo + hi) / 2; if (tz->trans[mid] <= t) lo = mid; else hi = mid; }
        ty = &tz->types[tz->idx[lo]];
    }
    *utoff = ty->utoff; *isdst = ty->isdst;
    unsigned i = 0; for (; ty->abbr[i] && i + 1 < TZ_ABBR_MAX; ++i) abbr[i] = ty->abbr[i]; abbr[i] = 0;
}

int64_t caldera_tz_local_to_unix(const caldera_tz *tz, int64_t local) {
    int cand[8], n = 0, d; char a[TZ_ABBR_MAX];
    for (int k = -28; k <= 28 && n < 8; ++k) {                                                          /* every offset in force within a day and a bit of the local time */
        int o; caldera_tz_at(tz, local + (int64_t)k * 3600, &o, &d, a);
        int seen = 0; for (int i = 0; i < n; ++i) if (cand[i] == o) seen = 1;
        if (!seen) cand[n++] = o;
    }
    int found = 0; int64_t best = 0, gap = 0; int have_gap = 0;
    for (int i = 0; i < n; ++i) {
        int64_t t = local - cand[i]; int x; caldera_tz_at(tz, t, &x, &d, a);
        if (x == cand[i]) { if (!found || t < best) best = t; found = 1; }                               /* a valid reading: in a repeated hour take the earlier */
        else if (x > cand[i] && (!have_gap || t > gap)) { gap = t; have_gap = 1; }                       /* just before a change that skips forward over this time */
    }
    if (found) return best;
    if (have_gap) return gap;                                                                           /* skipped hour: the offset from before the change */
    return local - cand[0];
}
