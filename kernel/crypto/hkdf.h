#ifndef CALDERA_CRYPTO_HKDF_H
#define CALDERA_CRYPTO_HKDF_H
#include <stddef.h>
#include <stdint.h>
/* HKDF with HMAC-SHA-256 (RFC 5869). expand refuses to produce more than 255 * 32 bytes, as the RFC requires. */
void caldera_hkdf_extract(const void *salt, size_t salt_length, const void *ikm, size_t ikm_length, uint8_t prk[32]);
int caldera_hkdf_expand(const uint8_t prk[32], const void *info, size_t info_length, void *okm, size_t okm_length);       /* 1 on success, 0 if okm_length is too large */
int caldera_hkdf(const void *salt, size_t salt_length, const void *ikm, size_t ikm_length, const void *info, size_t info_length, void *okm, size_t okm_length);
#endif
