#ifndef CALDERA_CRYPTO_X25519_H
#define CALDERA_CRYPTO_X25519_H
#include <stdint.h>
/* X25519 (RFC 7748): elliptic-curve Diffie-Hellman on Curve25519. The scalar is clamped as the RFC says; the field arithmetic is the
 * compact 16x16-bit-limb construction from TweetNaCl (public domain), written without secret-dependent branches or table lookups.
 * caldera_x25519 returns 0 if the result is all zero (a low-order peer point), which callers must treat as failure. */
int caldera_x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32]);
void caldera_x25519_base(uint8_t out[32], const uint8_t scalar[32]);          /* scalar * 9: the public key for a private key */
#endif
