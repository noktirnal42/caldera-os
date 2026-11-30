#ifndef CALDERA_CRYPTO_ECDSA_H
#define CALDERA_CRYPTO_ECDSA_H
#include <stddef.h>
#include <stdint.h>
/* ECDSA signature VERIFICATION over NIST P-256 and P-384 (FIPS 186-4), and RSA PKCS#1 v1.5 / PSS verification (RFC 8017), for TLS and X.509.
 * Verification only: everything here handles public data, so none of it is constant-time. Checked against Python's cryptography package. */
typedef enum { CALDERA_P256 = 0, CALDERA_P384 = 1 } caldera_curve;
typedef enum { CALDERA_HASH_SHA256 = 0, CALDERA_HASH_SHA384 = 1 } caldera_hash_alg;
/* pub: SEC1 uncompressed point (0x04 || X || Y). hash: the message digest. r, s: big-endian integers (any length up to the curve size).
 * Returns 1 only for a valid signature; a point not on the curve, r or s out of [1, n-1], or any malformed input gives 0. */
int caldera_ecdsa_verify(caldera_curve curve, const uint8_t *pub, size_t pub_len, const uint8_t *hash, size_t hash_len,
                         const uint8_t *r, size_t r_len, const uint8_t *s, size_t s_len);
/* RSA with a public key (n, e as big-endian bytes; modulus of 2048..4096 bits). `hash` is the digest of the signed message. */
int caldera_rsa_pkcs1_verify(const uint8_t *n, size_t n_len, const uint8_t *e, size_t e_len, caldera_hash_alg alg, const uint8_t *hash, const uint8_t *sig, size_t sig_len);
int caldera_rsa_pss_verify(const uint8_t *n, size_t n_len, const uint8_t *e, size_t e_len, caldera_hash_alg alg, const uint8_t *hash, const uint8_t *sig, size_t sig_len);   /* MGF1 with the same hash, salt length = hash length */
#endif
