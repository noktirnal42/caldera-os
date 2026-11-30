#ifndef CALDERA_CRYPTO_ED25519_H
#define CALDERA_CRYPTO_ED25519_H
#include <stddef.h>
#include <stdint.h>
/* Ed25519 signatures (RFC 8032, pure Ed25519, no context). A private key is a 32-byte seed; the public key is derived from it.
 * Verified against the RFC test vectors and against Python's cryptography package (tests/ed25519_test.c). Signing is deterministic.
 * verify returns 1 for a valid signature and 0 for anything else, including S >= L and public keys that are not curve points. */
void caldera_ed25519_pubkey(uint8_t pub[32], const uint8_t seed[32]);
void caldera_ed25519_sign(uint8_t sig[64], const void *msg, size_t length, const uint8_t seed[32], const uint8_t pub[32]);
int caldera_ed25519_verify(const uint8_t sig[64], const void *msg, size_t length, const uint8_t pub[32]);
#endif
