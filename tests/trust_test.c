#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/update_trust.h"
#include "../kernel/crypto/ed25519.h"

static uint8_t seed[6][32], pub[6][32];
static void hexs(const uint8_t *k, char *o) { static const char h[] = "0123456789abcdef"; for (int i = 0; i < 32; ++i) { o[2*i] = h[k[i] >> 4]; o[2*i+1] = h[k[i] & 15]; } o[64] = 0; }
static caldera_manifest mf(int nt, const int *t, int nr, const int *r) {
    caldera_manifest m; memset(&m, 0, sizeof m);
    for (int i = 0; i < nt; ++i) memcpy(m.trust[m.ntrust++], pub[t[i]], 32);
    for (int i = 0; i < nr; ++i) memcpy(m.revoke[m.nrevoke++], pub[r[i]], 32);
    return m;
}
static int has(const caldera_trust *t, int k) { for (unsigned i = 0; i < t->n_active; ++i) if (!memcmp(t->active[i], pub[k], 32)) return 1; return 0; }
static int revoked(const caldera_trust *t, int k) { for (unsigned i = 0; i < t->n_revoked; ++i) if (!memcmp(t->revoked[i], pub[k], 32)) return 1; return 0; }

int main(void) {
    for (int k = 0; k < 6; ++k) { for (int i = 0; i < 32; ++i) seed[k][i] = (uint8_t)(k * 41 + i * 7 + 3); caldera_ed25519_pubkey(pub[k], seed[k]); }
    char h[6][65]; for (int k = 0; k < 6; ++k) hexs(pub[k], h[k]);
    caldera_trust t; char file[2048];

    /* parsing: the original single-key file, comments, CRLF, revoked entries, order independence */
    snprintf(file, sizeof file, "%s\n", h[0]); assert(caldera_trust_parse(file, strlen(file), &t) == 0 && t.n_active == 1 && has(&t, 0));
    snprintf(file, sizeof file, "# vendor keys\r\n\r\n  %s  \r\nrevoked %s\n%s\n", h[0], h[1], h[2]);
    assert(caldera_trust_parse(file, strlen(file), &t) == 0 && t.n_active == 2 && has(&t, 0) && has(&t, 2) && revoked(&t, 1) && !has(&t, 1));
    snprintf(file, sizeof file, "%s\nrevoked %s\n", h[0], h[0]);                                   /* revoked wins, wherever it appears */
    assert(caldera_trust_parse(file, strlen(file), &t) == TRUST_E_NO_KEYS);
    snprintf(file, sizeof file, "revoked %s\n%s\n%s\n", h[0], h[0], h[3]); assert(caldera_trust_parse(file, strlen(file), &t) == 0 && t.n_active == 1 && has(&t, 3));
    assert(caldera_trust_parse("", 0, &t) == TRUST_E_NO_KEYS);
    snprintf(file, sizeof file, "%s extra\n", h[0]); assert(caldera_trust_parse(file, strlen(file), &t) == TRUST_E_SYNTAX);
    snprintf(file, sizeof file, "%.63s\n", h[0]); assert(caldera_trust_parse(file, strlen(file), &t) == TRUST_E_SYNTAX);
    snprintf(file, sizeof file, "%.63sg\n", h[0]); assert(caldera_trust_parse(file, strlen(file), &t) == TRUST_E_SYNTAX);
    snprintf(file, sizeof file, "revoke %s\n", h[0]); assert(caldera_trust_parse(file, strlen(file), &t) == TRUST_E_SYNTAX);                    /* the word is "revoked" */
    snprintf(file, sizeof file, "%s\n\x01\n", h[0]); assert(caldera_trust_parse(file, strlen(file), &t) == TRUST_E_SYNTAX);
    { char many[2048] = ""; for (int i = 0; i < 9; ++i) { uint8_t k[32]; memset(k, i + 1, 32); char hh[65]; hexs(k, hh); strcat(many, hh); strcat(many, "\n"); }
      assert(caldera_trust_parse(many, strlen(many), &t) == TRUST_E_FULL); }

    /* verification: any trusted key may sign; others and revoked keys may not; tampering fails */
    snprintf(file, sizeof file, "%s\n%s\nrevoked %s\n", h[0], h[1], h[2]); assert(caldera_trust_parse(file, strlen(file), &t) == 0);
    const char text[] = "caldera-manifest 1\nchannel stable\nserial 9\nversion 1\n"; uint8_t sig[64]; unsigned who = 99;
    for (int k = 0; k < 4; ++k) {
        caldera_ed25519_sign(sig, text, sizeof text - 1, seed[k], pub[k]);
        int want = k == 0 || k == 1;
        assert(caldera_trust_verify(&t, text, sizeof text - 1, sig, &who) == want);
        if (want) assert(who == (unsigned)k);
    }
    caldera_ed25519_sign(sig, text, sizeof text - 1, seed[1], pub[1]); sig[10] ^= 1; assert(!caldera_trust_verify(&t, text, sizeof text - 1, sig, 0));
    caldera_ed25519_sign(sig, text, sizeof text - 1, seed[1], pub[1]); assert(!caldera_trust_verify(&t, text, sizeof text - 2, sig, 0) && !caldera_trust_verify(0, text, 5, sig, 0));

    /* rotation: trust the new key, then retire the old one, in two steps */
    snprintf(file, sizeof file, "%s\n", h[0]); caldera_trust_parse(file, strlen(file), &t);
    { int tr[] = { 1 }; caldera_manifest m = mf(1, tr, 0, 0); assert(caldera_trust_apply(&t, &m) == 0 && has(&t, 0) && has(&t, 1)); assert(caldera_trust_apply(&t, &m) == 0 && t.n_active == 2); }   /* idempotent */
    { int rv[] = { 0 }; caldera_manifest m = mf(0, 0, 1, rv); assert(caldera_trust_apply(&t, &m) == 0 && !has(&t, 0) && has(&t, 1) && revoked(&t, 0));
      assert(caldera_trust_apply(&t, &m) == 0 && t.n_revoked == 1); }                                                                  /* revoking twice changes nothing */
    caldera_ed25519_sign(sig, text, sizeof text - 1, seed[0], pub[0]); assert(!caldera_trust_verify(&t, text, sizeof text - 1, sig, 0));   /* the retired key no longer works */
    /* a revoked key can never come back, in any manifest, even one the new key signed */
    { int tr[] = { 0 }; caldera_manifest m = mf(1, tr, 0, 0); caldera_trust before = t; assert(caldera_trust_apply(&t, &m) == TRUST_E_RETRUST_REVOKED && !memcmp(&before, &t, sizeof t)); }
    /* never leave no key; refused changes leave the set untouched (all or nothing) */
    { int rv[] = { 1 }; caldera_manifest m = mf(0, 0, 1, rv); caldera_trust before = t; assert(caldera_trust_apply(&t, &m) == TRUST_E_LOCKOUT && !memcmp(&before, &t, sizeof t)); }
    { int tr[] = { 2, 0 }; caldera_manifest m = mf(2, tr, 0, 0); caldera_trust before = t; assert(caldera_trust_apply(&t, &m) == TRUST_E_RETRUST_REVOKED && !memcmp(&before, &t, sizeof t) && !has(&t, 2)); }   /* the first is fine, the second poisons the whole change */
    { int tr[] = { 2 }, rv[] = { 2 }; caldera_manifest m = mf(1, tr, 1, rv); caldera_trust before = t; assert(caldera_trust_apply(&t, &m) == TRUST_E_RETRUST_REVOKED && !memcmp(&before, &t, sizeof t)); }
    { int tr[] = { 2 }, rv[] = { 1 }; caldera_manifest m = mf(1, tr, 1, rv); assert(caldera_trust_apply(&t, &m) == 0 && has(&t, 2) && !has(&t, 1) && revoked(&t, 1)); }   /* rotate away from the current key in one step */
    /* capacity */
    { caldera_trust f; memset(&f, 0, sizeof f); for (unsigned i = 0; i < CALDERA_TRUST_MAX_ACTIVE; ++i) memset(f.active[i], i + 1, 32); f.n_active = CALDERA_TRUST_MAX_ACTIVE;
      int tr[] = { 5 }; caldera_manifest m = mf(1, tr, 0, 0); assert(caldera_trust_apply(&f, &m) == TRUST_E_FULL); }

    /* serialisation round trip, and refusal to overflow */
    { caldera_trust a; snprintf(file, sizeof file, "%s\n%s\nrevoked %s\nrevoked %s\n", h[0], h[1], h[2], h[3]); assert(caldera_trust_parse(file, strlen(file), &a) == 0);
      char out[1024]; size_t n = caldera_trust_serialize(&a, out, sizeof out); assert(n == 2 * 65 + 2 * 73);
      caldera_trust b; assert(caldera_trust_parse(out, n, &b) == 0 && b.n_active == 2 && b.n_revoked == 2 && !memcmp(a.active, b.active, sizeof a.active[0] * 2) && !memcmp(a.revoked, b.revoked, sizeof a.revoked[0] * 2));
      assert(caldera_trust_serialize(&a, out, n) == 0 && caldera_trust_serialize(&a, out, n + 1) == n); }

    /* fuzz: random and mutated key files never crash, and a successful parse always yields a consistent set (no key both active and revoked) */
    srand(7);
    for (int it = 0; it < 20000; ++it) {
        char buf[600]; size_t n = (size_t)(rand() % 500);
        if (it & 1) { snprintf(buf, sizeof buf, "%s\nrevoked %s\n%s\n", h[0], h[1], h[2]); n = strlen(buf); for (int k = 0; k < 4; ++k) buf[rand() % n] = (char)(rand() % 256); }
        else for (size_t i = 0; i < n; ++i) buf[i] = (char)(rand() % 256);
        caldera_trust f; int r = caldera_trust_parse(buf, n, &f);
        if (r == 0) { assert(f.n_active >= 1); for (unsigned i = 0; i < f.n_active; ++i) for (unsigned j = 0; j < f.n_revoked; ++j) assert(memcmp(f.active[i], f.revoked[j], 32)); }
    }
    puts("update trust tests passed");
    return 0;
}
