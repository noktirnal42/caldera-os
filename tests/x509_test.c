#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/x509.h"

static size_t unhex(const char *s, uint8_t *out, size_t cap) { size_t n = strlen(s) / 2; assert(n <= cap); for (size_t i = 0; i < n; ++i) { unsigned v; sscanf(s + 2 * i, "%2x", &v); out[i] = (uint8_t)v; } return n; }
static const struct { const char *name; int code; } CODES[] = { {"OK", X509_OK}, {"PARSE", X509_E_PARSE}, {"CRITICAL", X509_E_CRITICAL}, {"NO_ANCHOR", X509_E_NO_ANCHOR}, {"SIGNATURE", X509_E_SIGNATURE},
    {"EXPIRED", X509_E_EXPIRED}, {"NOT_YET", X509_E_NOT_YET}, {"HOSTNAME", X509_E_HOSTNAME}, {"NOT_CA", X509_E_NOT_CA}, {"PATHLEN", X509_E_PATHLEN}, {"USAGE", X509_E_USAGE}, {"EMPTY", X509_E_EMPTY} };

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *f = fopen(argv[1], "r"); assert(f);
    static char line[400000]; static uint8_t anchors[200000], store[16][8000];
    int cases = 0, ok = 0;
    while (fgets(line, sizeof line, f)) {
        char *tok[7]; int nt = 0; for (char *p = strtok(line, " \n"); p && nt < 7;) { tok[nt++] = p; p = strtok(0, " \n"); }
        if (nt < 7) continue;
        /* the case name may contain spaces: re-split by taking the last 5 tokens from the end instead */
    }
    rewind(f);
    while (fgets(line, sizeof line, f)) {
        char *fields[64]; int nf = 0; for (char *p = strtok(line, " \n"); p && nf < 64; p = strtok(0, " \n")) fields[nf++] = p;
        assert(nf >= 7 && !strcmp(fields[0], "x509"));
        char *chain_s = fields[nf - 1], *anch_s = fields[nf - 2], *exp_s = fields[nf - 3], *now_s = fields[nf - 4], *host = fields[nf - 5];
        char name[200] = ""; for (int i = 1; i < nf - 5; ++i) { strcat(name, i > 1 ? " " : ""); strcat(name, fields[i]); }
        int want = -999; for (unsigned i = 0; i < sizeof CODES / sizeof CODES[0]; ++i) if (!strcmp(CODES[i].name, exp_s)) want = CODES[i].code; assert(want != -999);
        size_t apos = 0; if (strcmp(anch_s, "-")) for (char *a = strtok(anch_s, ","); a; a = strtok(0, ",")) { static uint8_t tmp[8000]; size_t n = unhex(a, tmp, sizeof tmp); anchors[apos] = (uint8_t)(n >> 24); anchors[apos + 1] = (uint8_t)(n >> 16); anchors[apos + 2] = (uint8_t)(n >> 8); anchors[apos + 3] = (uint8_t)n; memcpy(anchors + apos + 4, tmp, n); apos += 4 + n; }
        x509_span chain[8]; unsigned nc = 0; if (strcmp(chain_s, "-")) for (char *c = strtok(chain_s, ","); c && nc < 8; c = strtok(0, ",")) { size_t n = unhex(c, store[nc], sizeof store[nc]); chain[nc].p = store[nc]; chain[nc].n = n; ++nc; }
        caldera_trust_anchors ta = { anchors, apos }; caldera_x509_result res;
        int got = caldera_x509_verify_chain(chain, nc, &ta, host, atoll(now_s), &res);
        if (got != want) { fprintf(stderr, "x509 case '%s': wanted %s (%d), got %d (%s)\n", name, exp_s, want, got, caldera_x509_error(got)); return 1; }
        if (got == X509_OK) { assert(res.anchor_index >= 0); assert(res.time_checked == (atoll(now_s) != 0)); }
        ++cases; ok += want == X509_OK;
    }
    fclose(f);
    /* fuzz: mutated and random DER never crashes the parser or the validator */
    srand(11);
    f = fopen(argv[1], "r"); assert(f); static uint8_t base[8000]; size_t bl = 0;
    while (fgets(line, sizeof line, f)) { char *p = strtok(line, " \n"); (void)p; char *last = 0; for (p = strtok(0, " \n"); p; p = strtok(0, " \n")) last = p; if (last && strcmp(last, "-")) { char *c = strtok(last, ","); bl = unhex(c, base, sizeof base); break; } }
    fclose(f); assert(bl > 100);
    for (int it = 0; it < 60000; ++it) {
        static uint8_t m[8000]; memcpy(m, base, bl); size_t ml = bl;
        int k = 1 + rand() % 4; for (int j = 0; j < k; ++j) m[rand() % ml] = (uint8_t)rand();
        if (it % 7 == 0) ml = (size_t)(rand() % (int)bl);
        caldera_x509 c; caldera_x509_parse(m, ml, &c);
        x509_span sp = { m, ml }; caldera_trust_anchors ta = { 0, 0 }; caldera_x509_verify_chain(&sp, 1, &ta, "example.test", 0, 0);
    }
    for (int it = 0; it < 20000; ++it) { static uint8_t g[300]; size_t n = (size_t)(rand() % 300); for (size_t i = 0; i < n; ++i) g[i] = (uint8_t)rand(); if (n > 2 && (it & 1)) { g[0] = 0x30; g[1] = (uint8_t)(n - 2); } caldera_x509 c; caldera_x509_parse(g, n, &c); }
    printf("x509: %d chain cases (%d valid) behave as expected, 80000 mutated inputs handled\n", cases, ok);
    return 0;
}
