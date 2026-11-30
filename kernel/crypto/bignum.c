#include "bignum.h"

int bn_from_bytes(uint32_t *out, uint32_t limbs, const uint8_t *bytes, size_t len) {
    for (uint32_t i = 0; i < limbs; ++i) out[i] = 0;
    size_t skip = 0; while (skip < len && bytes[skip] == 0) ++skip;
    if (len - skip > (size_t)limbs * 4) return 0;
    for (size_t i = 0; i < len - skip; ++i) { size_t pos = len - 1 - i - 0; out[i / 4] |= (uint32_t)bytes[pos] << (8 * (i % 4)); }
    return 1;
}
void bn_to_bytes(uint8_t *out, size_t len, const uint32_t *a, uint32_t limbs) {
    for (size_t i = 0; i < len; ++i) { size_t li = i / 4; out[len - 1 - i] = li < limbs ? (uint8_t)(a[li] >> (8 * (i % 4))) : 0; }
}
int bn_cmp(const uint32_t *a, const uint32_t *b, uint32_t n) { for (uint32_t i = n; i-- > 0;) { if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1; } return 0; }
int bn_is_zero(const uint32_t *a, uint32_t n) { for (uint32_t i = 0; i < n; ++i) if (a[i]) return 0; return 1; }
uint32_t bn_bits(const uint32_t *a, uint32_t n) { for (uint32_t i = n; i-- > 0;) if (a[i]) { uint32_t b = 32; while (!(a[i] >> (b - 1))) --b; return i * 32 + b; } return 0; }

static uint32_t sub_n(uint32_t *r, const uint32_t *a, const uint32_t *b, uint32_t n) {       /* r = a - b, returns the borrow */
    uint64_t borrow = 0;
    for (uint32_t i = 0; i < n; ++i) { uint64_t d = (uint64_t)a[i] - b[i] - borrow; r[i] = (uint32_t)d; borrow = (d >> 63) & 1; }
    return (uint32_t)borrow;
}
static uint32_t add_n(uint32_t *r, const uint32_t *a, const uint32_t *b, uint32_t n) {
    uint64_t carry = 0;
    for (uint32_t i = 0; i < n; ++i) { uint64_t s = (uint64_t)a[i] + b[i] + carry; r[i] = (uint32_t)s; carry = s >> 32; }
    return (uint32_t)carry;
}

void bn_mod_add(const bn_mont *c, uint32_t *r, const uint32_t *a, const uint32_t *b) {
    uint32_t t[BN_MAX_LIMBS]; uint32_t carry = add_n(t, a, b, c->n);
    uint32_t u[BN_MAX_LIMBS]; uint32_t borrow = sub_n(u, t, c->m, c->n);
    const uint32_t *src = (carry || !borrow) ? u : t;
    for (uint32_t i = 0; i < c->n; ++i) r[i] = src[i];
}
void bn_mod_sub(const bn_mont *c, uint32_t *r, const uint32_t *a, const uint32_t *b) {
    uint32_t t[BN_MAX_LIMBS]; uint32_t borrow = sub_n(t, a, b, c->n);
    if (borrow) add_n(t, t, c->m, c->n);
    for (uint32_t i = 0; i < c->n; ++i) r[i] = t[i];
}

void bn_mont_mul(const bn_mont *c, uint32_t *r, const uint32_t *a, const uint32_t *b) {
    uint32_t n = c->n; uint32_t t[BN_MAX_LIMBS + 2];
    for (uint32_t i = 0; i < n + 2; ++i) t[i] = 0;
    for (uint32_t i = 0; i < n; ++i) {
        uint64_t carry = 0;
        for (uint32_t j = 0; j < n; ++j) { uint64_t v = (uint64_t)t[j] + (uint64_t)a[j] * b[i] + carry; t[j] = (uint32_t)v; carry = v >> 32; }
        uint64_t v = (uint64_t)t[n] + carry; t[n] = (uint32_t)v; t[n + 1] = (uint32_t)(v >> 32);
        uint32_t q = t[0] * c->n0inv;
        carry = ((uint64_t)t[0] + (uint64_t)q * c->m[0]) >> 32;
        for (uint32_t j = 1; j < n; ++j) { uint64_t w = (uint64_t)t[j] + (uint64_t)q * c->m[j] + carry; t[j - 1] = (uint32_t)w; carry = w >> 32; }
        v = (uint64_t)t[n] + carry; t[n - 1] = (uint32_t)v; t[n] = t[n + 1] + (uint32_t)(v >> 32);
    }
    uint32_t u[BN_MAX_LIMBS]; uint32_t borrow = sub_n(u, t, c->m, n);
    const uint32_t *src = (t[n] || !borrow) ? u : t;
    for (uint32_t i = 0; i < n; ++i) r[i] = src[i];
}

int bn_mont_init(bn_mont *c, const uint32_t *mod, uint32_t n) {
    if (!n || n > BN_MAX_LIMBS || !(mod[0] & 1) || !mod[n - 1]) return 0;
    c->n = n;
    for (uint32_t i = 0; i < n; ++i) c->m[i] = mod[i];
    uint32_t inv = 1; for (int i = 0; i < 5; ++i) inv *= 2 - mod[0] * inv;          /* Newton: inverse of m0 modulo 2^32 */
    c->n0inv = (uint32_t)(0u - inv);
    /* R^2 mod m by doubling 1 for 2*32*n steps (R = 2^(32n)) */
    uint32_t x[BN_MAX_LIMBS]; for (uint32_t i = 0; i < n; ++i) x[i] = 0; x[0] = 1;
    for (uint32_t step = 0; step < 64 * n; ++step) bn_mod_add(c, x, x, x);
    for (uint32_t i = 0; i < n; ++i) c->r2[i] = x[i];
    return 1;
}
void bn_to_mont(const bn_mont *c, uint32_t *r, const uint32_t *a) { bn_mont_mul(c, r, a, c->r2); }
void bn_from_mont(const bn_mont *c, uint32_t *r, const uint32_t *a) { uint32_t one[BN_MAX_LIMBS]; for (uint32_t i = 0; i < c->n; ++i) one[i] = 0; one[0] = 1; bn_mont_mul(c, r, a, one); }
void bn_mod_one(const bn_mont *c, uint32_t *r) { uint32_t one[BN_MAX_LIMBS]; for (uint32_t i = 0; i < c->n; ++i) one[i] = 0; one[0] = 1; bn_to_mont(c, r, one); }

void bn_mod_exp(const bn_mont *c, uint32_t *r, const uint32_t *base, const uint32_t *exp, uint32_t exp_limbs) {
    uint32_t b[BN_MAX_LIMBS], acc[BN_MAX_LIMBS];
    bn_to_mont(c, b, base); bn_mod_one(c, acc);
    for (uint32_t i = bn_bits(exp, exp_limbs); i-- > 0;) {
        bn_mont_mul(c, acc, acc, acc);
        if ((exp[i / 32] >> (i % 32)) & 1) bn_mont_mul(c, acc, acc, b);
    }
    bn_from_mont(c, r, acc);
}
