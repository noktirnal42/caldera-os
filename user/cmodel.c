#include "cmodel.h"
typedef struct { const char *p; int err; } parser;
#define LIM 9223372036854775807ll
static void range_err(parser *ps);
/* trunc(a * b / c) for a, b, c with |a|, |b| <= LIM and c > 0, using a 128-bit product and shift-subtract division (no compiler-rt: programs are freestanding). Sets *over when the result does not fit. */
static int64_t mul_div(int64_t a, int64_t b, uint64_t c, int *over) {
    int neg = (a < 0) != (b < 0); uint64_t x = a < 0 ? (uint64_t)(-a) : (uint64_t)a, y = b < 0 ? (uint64_t)(-b) : (uint64_t)b;
    uint64_t xl = x & 0xFFFFFFFFu, xh = x >> 32, yl = y & 0xFFFFFFFFu, yh = y >> 32;
    uint64_t ll = xl * yl, lh = xl * yh, hl = xh * yl, hh = xh * yh;
    uint64_t mid = (ll >> 32) + (lh & 0xFFFFFFFFu) + (hl & 0xFFFFFFFFu);
    uint64_t lo = (ll & 0xFFFFFFFFu) | (mid << 32), hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
    uint64_t rem = 0, q_hi = 0, q_lo = 0;                                                      /* (hi:lo) / c, one bit at a time */
    for (int i = 127; i >= 0; --i) {
        int bit = i >= 64 ? (int)((hi >> (i - 64)) & 1) : (int)((lo >> i) & 1);
        int carry = (int)(rem >> 63); rem = (rem << 1) | (uint64_t)bit;
        if (carry || rem >= c) { rem -= c; if (i >= 64) q_hi |= 1ull << (i - 64); else q_lo |= 1ull << i; }
    }
    if (q_hi || q_lo > (uint64_t)LIM) { *over = 1; return 0; }
    return neg ? -(int64_t)q_lo : (int64_t)q_lo;
}
static int64_t expr(parser *ps);
static void range_err(parser *ps) { if (!ps->err) ps->err = CM_E_RANGE; }
static void skip(parser *ps) { while (*ps->p == ' ') ++ps->p; }
static void fail(parser *ps, int e) { if (!ps->err) ps->err = e; }
static int64_t number(parser *ps) {
    int64_t whole = 0, frac = 0; int digits = 0, fd = 0, dot = 0, over = 0;
    for (;; ++ps->p) {
        char c = *ps->p;
        if (c >= '0' && c <= '9') { ++digits; if (dot) { ++fd; if (fd <= 6) frac = frac * 10 + (c - '0'); } else if (whole > (LIM - 9) / 10) over = 1; else whole = whole * 10 + (c - '0'); }
        else if (c == '.' && !dot) dot = 1;
        else break;
    }
    if (!digits) { fail(ps, CM_E_SYNTAX); return 0; }
    if (fd > 6) { fail(ps, CM_E_SYNTAX); return 0; }                                          /* more than 6 decimals: refused, not rounded */
    while (fd < 6) { frac *= 10; ++fd; }
    if (over || whole > (LIM - frac) / CM_SCALE) { fail(ps, CM_E_RANGE); return 0; }
    return whole * CM_SCALE + frac;
}
static int64_t primary(parser *ps) {
    skip(ps);
    if (*ps->p == '(') { ++ps->p; int64_t v = expr(ps); skip(ps); if (*ps->p != ')') { fail(ps, CM_E_SYNTAX); return 0; } ++ps->p; return v; }
    return number(ps);
}
static int64_t unary(parser *ps) {
    skip(ps);
    if (*ps->p == '-') { ++ps->p; return -unary(ps); }                              /* (the magnitude is at most LIM, so negation cannot overflow) */
    if (*ps->p == '+') { ++ps->p; return unary(ps); }
    return primary(ps);
}
static int64_t term(parser *ps) {
    int64_t v = unary(ps);
    for (;;) {
        skip(ps); char op = *ps->p;
        if (op != '*' && op != '/') return v;
        ++ps->p; int64_t r = unary(ps); if (ps->err) return 0;
        int over = 0;
        if (op == '*') v = mul_div(v, r, CM_SCALE, &over);
        else if (r == 0) { fail(ps, CM_E_DIVZERO); return 0; }
        else v = mul_div(v, CM_SCALE, (uint64_t)(r < 0 ? -r : r), &over), v = r < 0 ? -v : v;
        if (over) { range_err(ps); return 0; }
    }
}
static int64_t expr(parser *ps) {
    int64_t v = term(ps);
    for (;;) {
        skip(ps); char op = *ps->p;
        if (op != '+' && op != '-') return v;
        ++ps->p; int64_t r = term(ps); if (ps->err) return 0;
        int64_t out; int over = op == '+' ? __builtin_add_overflow(v, r, &out) : __builtin_sub_overflow(v, r, &out);
        if (over || out > LIM || out < -LIM) { range_err(ps); return 0; }
        v = out;
    }
}
int cm_eval(const char *s, int64_t *value) {
    parser ps = { s, 0 }; skip(&ps);
    if (!*ps.p) return CM_E_EMPTY;
    int64_t v = expr(&ps); skip(&ps);
    if (!ps.err && *ps.p) ps.err = CM_E_SYNTAX;
    if (ps.err) return ps.err;
    *value = v; return CM_OK;
}
void cm_format(int64_t v, char out[32]) {
    int n = 0; uint64_t a = v < 0 ? (uint64_t)(-(v + 1)) + 1u : (uint64_t)v;
    if (v < 0) out[n++] = '-';
    uint64_t whole = a / CM_SCALE, frac = a % CM_SCALE; char t[24]; int k = 0;
    do { t[k++] = (char)('0' + whole % 10); whole /= 10; } while (whole);
    while (k) out[n++] = t[--k];
    if (frac) { out[n++] = '.'; char f[6]; for (int i = 5; i >= 0; --i) { f[i] = (char)('0' + frac % 10); frac /= 10; } int e = 6; while (e > 0 && f[e - 1] == '0') --e; for (int i = 0; i < e; ++i) out[n++] = f[i]; }
    out[n] = 0;
}
void cm_init(cm_t *c) { unsigned char *z = (unsigned char *)c; for (unsigned i = 0; i < sizeof *c; ++i) z[i] = 0; }
const char *cm_err_text(int e) { return e == CM_E_SYNTAX ? "SYNTAX ERROR" : e == CM_E_DIVZERO ? "DIVIDE BY ZERO" : e == CM_E_RANGE ? "NUMBER TOO LARGE" : e == CM_E_EMPTY ? "NOTHING TO CALCULATE" : "ERROR"; }
static int is_op(int k) { return k == '+' || k == '-' || k == '*' || k == '/'; }
int cm_key(cm_t *c, int k) {
    if (k == 'C' || k == 'c' || k == 27) { cm_init(c); return 1; }
    if (k == '=' || k == '\n') {
        int64_t v; int e = cm_eval(c->expr, &v);
        c->err = e; c->has_result = e == CM_OK; if (e == CM_OK) cm_format(v, c->result); else c->result[0] = 0;
        if (e == CM_OK) { int n = 0; for (; c->result[n] && n < CM_EXPR - 1; ++n) c->expr[n] = c->result[n]; c->expr[n] = 0; c->len = n; }
        return 1;
    }
    if (k == 8 || k == 127) { if (c->len == 0) return 0; c->expr[--c->len] = 0; c->has_result = 0; c->err = 0; return 1; }
    int ok = (k >= '0' && k <= '9') || k == '.' || is_op(k) || k == '(' || k == ')';
    if (!ok) return 0;
    if (c->has_result && !is_op(k)) { c->len = 0; c->expr[0] = 0; }            /* a digit or '(' after a result starts over; an operator continues from it */
    c->has_result = 0; c->err = 0;
    if (c->len + 1 >= CM_EXPR) return 0;
    c->expr[c->len++] = (char)k; c->expr[c->len] = 0; return 1;
}
