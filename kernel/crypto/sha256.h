#ifndef CALDERA_CRYPTO_SHA256_H
#define CALDERA_CRYPTO_SHA256_H
#include <stddef.h>
#include <stdint.h>
/* SHA-256 (FIPS 180-4) and HMAC-SHA-256 (RFC 2104). Freestanding: no allocation, no libc. Verified against the standard test vectors
 * and against Python's hashlib/hmac in tests/sha256_test.c. Not constant-time with respect to the message length (it need not be). */
#define CALDERA_SHA256_BYTES 32u
#define CALDERA_SHA256_BLOCK 64u
typedef struct { uint32_t h[8]; uint64_t total; uint8_t block[CALDERA_SHA256_BLOCK]; uint32_t used; } caldera_sha256_ctx;
void caldera_sha256_init(caldera_sha256_ctx *c);
void caldera_sha256_update(caldera_sha256_ctx *c, const void *data, size_t length);
void caldera_sha256_final(caldera_sha256_ctx *c, uint8_t out[CALDERA_SHA256_BYTES]);      /* the context must be re-initialised before reuse */
void caldera_sha256(const void *data, size_t length, uint8_t out[CALDERA_SHA256_BYTES]);
void caldera_hmac_sha256(const void *key, size_t key_length, const void *data, size_t length, uint8_t out[CALDERA_SHA256_BYTES]);
/* Lowercase hex of a digest into out[65] (NUL-terminated), and a constant-time comparison of two digests (1 if equal). */
void caldera_sha256_hex(const uint8_t digest[CALDERA_SHA256_BYTES], char out[65]);
int caldera_digest_equal(const uint8_t *a, const uint8_t *b, size_t length);
#endif
