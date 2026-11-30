#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/crypto/hkdf.h"
static void hex(const uint8_t *d, size_t n, char *o) { for (size_t i = 0; i < n; ++i) snprintf(o + 2 * i, 3, "%02x", d[i]); }
static size_t unhex(const char *s, uint8_t *o) { size_t n = 0; for (; s[0] && s[1]; s += 2) { unsigned v; sscanf(s, "%2x", &v); o[n++] = (uint8_t)v; } return n; }
int main(void) {
    uint8_t ikm[100], salt[100], info[100], okm[100], prk[32]; char h[300];
    /* RFC 5869 test case 1 */
    size_t il = unhex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b", ikm), sl = unhex("000102030405060708090a0b0c", salt), nl = unhex("f0f1f2f3f4f5f6f7f8f9", info);
    caldera_hkdf_extract(salt, sl, ikm, il, prk); hex(prk, 32, h); assert(!strcmp(h, "077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5"));
    assert(caldera_hkdf_expand(prk, info, nl, okm, 42)); hex(okm, 42, h); assert(!strcmp(h, "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865"));
    /* test case 3: zero-length salt and info */
    il = unhex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b", ikm);
    assert(caldera_hkdf(0, 0, ikm, il, 0, 0, okm, 42)); hex(okm, 42, h); assert(!strcmp(h, "8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a96c8"));
    /* limits and edge sizes */
    uint8_t big[255 * 32 + 1]; assert(caldera_hkdf_expand(prk, info, nl, big, 255 * 32) == 1 && caldera_hkdf_expand(prk, info, nl, big, 255 * 32 + 1) == 0);
    assert(caldera_hkdf_expand(prk, info, nl, okm, 0) == 1);
    uint8_t a[64], b[64]; assert(caldera_hkdf_expand(prk, info, nl, a, 64) && caldera_hkdf_expand(prk, info, nl, b, 33) && !memcmp(a, b, 33));     /* a shorter output is a prefix */
    /* corpus for the independent oracle */
    for (int k = 0; k < 20; ++k) {
        uint8_t ik[64], sa[64], inf[64], out[130]; size_t ikl = (size_t)(1 + k * 2), sal = (size_t)(k % 3 ? k : 0), infl = (size_t)(k % 4 ? k * 2 : 0), ol = (size_t)(1 + k * 6);
        for (size_t i = 0; i < ikl; ++i) ik[i] = (uint8_t)(i * 7 + k); for (size_t i = 0; i < sal; ++i) sa[i] = (uint8_t)(i * 3 + k); for (size_t i = 0; i < infl; ++i) inf[i] = (uint8_t)(i * 5 + k);
        assert(caldera_hkdf(sa, sal, ik, ikl, inf, infl, out, ol)); hex(out, ol, h); printf("hkdf %d %zu %zu %zu %zu %s\n", k, ikl, sal, infl, ol, h);
    }
    puts("hkdf-tests passed");
    return 0;
}
