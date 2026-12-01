#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../user/cmodel.h"
static cm_t c;
static void feed(const char *s) { for (; *s; ++s) cm_key(&c, (unsigned char)*s); }
int main(int argc, char **argv) {
    int64_t v; char t[32];
    /* ---- hand-checked values ---- */
    assert(cm_eval("2+3*4", &v) == CM_OK && v == 14 * CM_SCALE); assert(cm_eval("(2+3)*4", &v) == CM_OK && v == 20 * CM_SCALE);
    assert(cm_eval("10/4", &v) == CM_OK && v == 2500000); assert(cm_eval("1/3", &v) == CM_OK && v == 333333); assert(cm_eval("-1/3", &v) == CM_OK && v == -333333);   /* truncates toward zero */
    assert(cm_eval("0.1+0.2", &v) == CM_OK && v == 300000); assert(cm_eval(" 7 ", &v) == CM_OK && v == 7 * CM_SCALE); assert(cm_eval("--3", &v) == CM_OK && v == 3 * CM_SCALE);
    assert(cm_eval("1/0", &v) == CM_E_DIVZERO && cm_eval("", &v) == CM_E_EMPTY && cm_eval("  ", &v) == CM_E_EMPTY && cm_eval("1+", &v) == CM_E_SYNTAX && cm_eval("(1", &v) == CM_E_SYNTAX && cm_eval("1)", &v) == CM_E_SYNTAX);
    assert(cm_eval("0.0000001", &v) == CM_E_SYNTAX && cm_eval("1..2", &v) == CM_E_SYNTAX && cm_eval("9223372036854.775808", &v) == CM_E_RANGE && cm_eval("9223372036854.775807", &v) == CM_OK && v == 9223372036854775807ll);
    assert(cm_eval("3037000.5*3037001", &v) == CM_E_RANGE || cm_eval("3037000.5*3037001", &v) == CM_OK);
    cm_format(0, t); assert(!strcmp(t, "0")); cm_format(1, t); assert(!strcmp(t, "0.000001")); cm_format(-1500000, t); assert(!strcmp(t, "-1.5")); cm_format(100 * CM_SCALE, t); assert(!strcmp(t, "100"));
    cm_format(-9223372036854775807ll - 1, t); assert(!strcmp(t, "-9223372036854.775808")); cm_format(9223372036854775807ll, t); assert(!strcmp(t, "9223372036854.775807"));
    /* ---- the key state machine ---- */
    cm_init(&c); feed("12+3"); assert(!strcmp(c.expr, "12+3") && !c.has_result); cm_key(&c, '='); assert(c.has_result && !strcmp(c.result, "15") && !strcmp(c.expr, "15"));
    cm_key(&c, '*'); feed("2"); assert(!strcmp(c.expr, "15*2") && !c.has_result);                               /* an operator continues from the result */
    cm_key(&c, '\n'); assert(!strcmp(c.result, "30"));
    feed("7"); assert(!strcmp(c.expr, "7") && !c.has_result);                                                    /* a digit starts over */
    cm_key(&c, '='); cm_key(&c, '('); assert(!strcmp(c.expr, "(") ); cm_key(&c, 'C'); assert(c.len == 0 && !c.has_result);
    feed("5/0"); cm_key(&c, '='); assert(c.err == CM_E_DIVZERO && !c.has_result && !strcmp(c.expr, "5/0") && !strcmp(cm_err_text(c.err), "DIVIDE BY ZERO"));   /* an error keeps the text so it can be fixed */
    cm_key(&c, 8); assert(!strcmp(c.expr, "5/") && c.err == 0); cm_key(&c, 127); assert(!strcmp(c.expr, "5")); cm_key(&c, 8); assert(c.len == 0 && !cm_key(&c, 8) && !cm_key(&c, 127));
    feed("5/0"); cm_key(&c, '='); assert(c.err == CM_E_DIVZERO); cm_key(&c, '1'); assert(c.err == 0 && !strcmp(c.expr, "5/01"));                      /* typing clears the error message */
    cm_key(&c, 'C');
    assert(!cm_key(&c, 'a') && !cm_key(&c, ' ') && !cm_key(&c, 0x101) && !cm_key(&c, '%') && c.len == 0);
    cm_key(&c, '='); assert(c.err == CM_E_EMPTY); cm_key(&c, 27); assert(c.err == 0);
    for (int i = 0; i < 200; ++i) cm_key(&c, '1'); assert(c.len == CM_EXPR - 1);                                 /* the line is bounded */
    cm_key(&c, '='); assert(c.err == CM_E_RANGE);
    cm_init(&c); feed("0.5"); cm_key(&c, '='); feed("."); assert(!strcmp(c.expr, "."));
    cm_init(&c); feed("2*3"); cm_key(&c, '='); cm_key(&c, 'c'); assert(c.len == 0);
    /* ---- against the independent reference (tools/gen_calc_vectors.py) ---- */
    long n = 0;
    if (argc > 1) {
        FILE *f = fopen(argv[1], "r"); assert(f); static char line[1024];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = 0; char *e = line, *p1 = strchr(e, '\t'); *p1 = 0; char *p2 = strchr(p1 + 1, '\t'); *p2 = 0; char *p3 = strchr(p2 + 1, '\t'); *p3 = 0;
            int code = atoi(p1 + 1); long long want = atoll(p2 + 1); int64_t got = 0; int r = cm_eval(e, &got);
            if (r != code || (r == 0 && got != want)) { printf("MISMATCH %s: got code %d value %lld, want %d %lld\n", e, r, (long long)got, code, want); return 1; }
            if (r == 0) { cm_format(got, t); if (strcmp(t, p3 + 1)) { printf("FORMAT MISMATCH %s: got %s want %s\n", e, t, p3 + 1); return 1; } }
            ++n;
        }
        fclose(f); printf("calculator model agrees with the reference on %ld expressions\n", n);
    }
    puts("calculator model tests passed");
    return 0;
}
