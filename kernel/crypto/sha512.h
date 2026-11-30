#ifndef CALDERA_CRYPTO_SHA512_H
#define CALDERA_CRYPTO_SHA512_H
#include <stddef.h>
#include <stdint.h>
/* SHA-512 (FIPS 180-4). Freestanding. The round constants are the first 64 bits of the fractional parts of the cube roots of the first
 * 80 primes (and the initial values of the square roots of the first 8), computed with integer arithmetic when this file was generated. */
#define CALDERA_SHA512_BYTES 64u
#define CALDERA_SHA512_BLOCK 128u
typedef struct { uint64_t h[8]; uint64_t total; uint8_t block[CALDERA_SHA512_BLOCK]; uint32_t used; } caldera_sha512_ctx;
void caldera_sha512_init(caldera_sha512_ctx *c);
void caldera_sha512_update(caldera_sha512_ctx *c, const void *data, size_t length);
void caldera_sha512_final(caldera_sha512_ctx *c, uint8_t out[CALDERA_SHA512_BYTES]);
/* SHA-384: the same engine with its own initial values; the digest is the first 48 bytes. Use caldera_sha512_update/final on a ctx from init384 (final writes 64 bytes: pass a 64-byte buffer and use the first 48). */
void caldera_sha384_init(caldera_sha512_ctx *c);
void caldera_sha384(const void *data, size_t length, uint8_t out[48]);
void caldera_sha512(const void *data, size_t length, uint8_t out[CALDERA_SHA512_BYTES]);
#endif
