#ifndef CALDERA_CRYPTO_CHACHA20POLY1305_H
#define CALDERA_CRYPTO_CHACHA20POLY1305_H
#include <stddef.h>
#include <stdint.h>
/* ChaCha20 (RFC 8439 section 2.4), Poly1305 (section 2.5) and the AEAD construction (section 2.8). Freestanding, no allocation.
 * Tag comparison is constant-time. A (key, nonce) pair must never encrypt two different messages. */
#define CALDERA_CHACHA_KEY 32u
#define CALDERA_CHACHA_NONCE 12u
#define CALDERA_POLY_TAG 16u
/* XOR `length` bytes of keystream (starting at block `counter`) into `in`, writing `out` (in == out is fine). */
void caldera_chacha20_xor(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], const void *in, void *out, size_t length);
void caldera_poly1305(const uint8_t key[32], const void *data, size_t length, uint8_t tag[16]);
/* Encrypts plaintext into ciphertext (same length) and writes the 16-byte tag. */
void caldera_aead_seal(const uint8_t key[32], const uint8_t nonce[12], const void *aad, size_t aad_length, const void *plain, size_t length, void *cipher, uint8_t tag[16]);
/* Returns 1 and writes the plaintext if the tag is valid; returns 0 and writes NOTHING otherwise. */
int caldera_aead_open(const uint8_t key[32], const uint8_t nonce[12], const void *aad, size_t aad_length, const void *cipher, size_t length, const uint8_t tag[16], void *plain);
#endif
