#ifndef CALDERA_CRYPTO_BIGNUM_H
#define CALDERA_CRYPTO_BIGNUM_H
#include <stddef.h>
#include <stdint.h>
/* Unsigned big integers as little-endian arrays of 32-bit limbs and Montgomery modular arithmetic over an odd modulus of up to 4096 bits.
 * This exists to VERIFY signatures (ECDSA, RSA) from public data: it is not constant-time and must not be used with secrets. */
#define BN_MAX_LIMBS 130u
typedef struct { uint32_t n; uint32_t m[BN_MAX_LIMBS]; uint32_t r2[BN_MAX_LIMBS]; uint32_t n0inv; } bn_mont;
/* Big-endian bytes <-> limbs. from_bytes returns 0 if the value needs more than `limbs` limbs. */
int bn_from_bytes(uint32_t *out, uint32_t limbs, const uint8_t *bytes, size_t len);
void bn_to_bytes(uint8_t *out, size_t len, const uint32_t *a, uint32_t limbs);     /* big-endian, zero padded to len */
int bn_cmp(const uint32_t *a, const uint32_t *b, uint32_t n);
int bn_is_zero(const uint32_t *a, uint32_t n);
uint32_t bn_bits(const uint32_t *a, uint32_t n);                                   /* position of the highest set bit + 1 */
/* Set up arithmetic modulo `mod` (n limbs, odd, top limb nonzero). Returns 0 on bad input. */
int bn_mont_init(bn_mont *c, const uint32_t *mod, uint32_t n);
void bn_mont_mul(const bn_mont *c, uint32_t *r, const uint32_t *a, const uint32_t *b);   /* a*b/R mod m (r may alias a or b) */
void bn_to_mont(const bn_mont *c, uint32_t *r, const uint32_t *a);                       /* a < m required */
void bn_from_mont(const bn_mont *c, uint32_t *r, const uint32_t *a);
void bn_mod_add(const bn_mont *c, uint32_t *r, const uint32_t *a, const uint32_t *b);    /* works in either domain */
void bn_mod_sub(const bn_mont *c, uint32_t *r, const uint32_t *a, const uint32_t *b);
void bn_mod_one(const bn_mont *c, uint32_t *r);                                          /* 1 in Montgomery form (R mod m) */
/* r = base^exp mod m with `base` and `r` in the normal domain (base < m), exp little-endian exp_limbs. */
void bn_mod_exp(const bn_mont *c, uint32_t *r, const uint32_t *base, const uint32_t *exp, uint32_t exp_limbs);
#endif
