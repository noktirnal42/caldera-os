#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/crypto/ecdsa.h"
#include "../kernel/crypto/sha512.h"

static size_t unhex(const char *s, uint8_t *out, size_t cap) {
    if (!strcmp(s, "-")) return 0;
    size_t n = strlen(s) / 2; assert(n <= cap);
    for (size_t i = 0; i < n; ++i) { unsigned v; sscanf(s + 2 * i, "%2x", &v); out[i] = (uint8_t)v; }
    return n;
}
int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *f = fopen(argv[1], "r"); assert(f);
    static char line[20000]; static uint8_t a[1200], b[1200], c[1200], d[1200], e[1200];
    int sha = 0, ec = 0, ecok = 0, rsa = 0, rsaok = 0;
    while (fgets(line, sizeof line, f)) {
        char *tok[10]; int nt = 0; for (char *p = strtok(line, " \n"); p && nt < 10; p = strtok(0, " \n")) tok[nt++] = p;
        if (!nt) continue;
        if (!strcmp(tok[0], "sha384")) { size_t n = unhex(tok[1], a, sizeof a); uint8_t dg[48]; caldera_sha384(a, n, dg); char hx[100]; for (int i = 0; i < 48; ++i) snprintf(hx + 2 * i, 3, "%02x", dg[i]); assert(!strcmp(hx, tok[2])); ++sha; }
        else if (!strcmp(tok[0], "ecdsa")) {
            caldera_curve k = !strcmp(tok[1], "p256") ? CALDERA_P256 : CALDERA_P384;
            size_t pl = unhex(tok[2], a, sizeof a), hl = unhex(tok[3], b, sizeof b), rl = unhex(tok[4], c, sizeof c), sl = unhex(tok[5], d, sizeof d); int want = atoi(tok[6]);
            int got = caldera_ecdsa_verify(k, a, pl, b, hl, c, rl, d, sl);
            if (got != want) { fprintf(stderr, "ECDSA %s: wanted %d got %d (line %d)\n", tok[1], want, got, ec); abort(); }
            ++ec; ecok += want;
        } else if (!strcmp(tok[0], "rsa")) {
            int pss = !strcmp(tok[1], "pss"); caldera_hash_alg h = !strcmp(tok[2], "sha384") ? CALDERA_HASH_SHA384 : CALDERA_HASH_SHA256;
            size_t nl = unhex(tok[3], a, sizeof a), el = unhex(tok[4], b, sizeof b); unhex(tok[5], c, sizeof c); size_t sl = unhex(tok[6], d, sizeof d); int want = atoi(tok[7]);
            int got = pss ? caldera_rsa_pss_verify(a, nl, b, el, h, c, d, sl) : caldera_rsa_pkcs1_verify(a, nl, b, el, h, c, d, sl);
            if (got != want) { fprintf(stderr, "RSA %s %s %zu-bit: wanted %d got %d (case %d)\n", tok[1], tok[2], nl * 8, want, got, rsa); abort(); }
            ++rsa; rsaok += want;
        }
    }
    fclose(f); (void)e;
    /* garbage inputs never crash */
    srand(3); for (int i = 0; i < 300; ++i) { for (int k = 0; k < 200; ++k) a[k] = (uint8_t)rand(); a[0] = 4; for (int k = 0; k < 100; ++k) b[k] = (uint8_t)rand();
        caldera_ecdsa_verify(CALDERA_P256, a, 65, b, 32, b, 32, b + 32, 32); caldera_ecdsa_verify(CALDERA_P384, a, 97, b, 48, b, 48, b, 48); }
    assert(!caldera_ecdsa_verify(CALDERA_P256, 0, 65, b, 32, b, 32, b, 32) && !caldera_ecdsa_verify((caldera_curve)7, a, 65, b, 32, b, 32, b, 32));
    printf("sha384: %d, ecdsa: %d cases (%d valid), rsa: %d cases (%d valid) all agree with Python cryptography\n", sha, ec, ecok, rsa, rsaok);
    return 0;
}
