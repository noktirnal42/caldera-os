#include "hkdf.h"
#include "sha256.h"

void caldera_hkdf_extract(const void *salt, size_t salt_length, const void *ikm, size_t ikm_length, uint8_t prk[32]) {
    static const uint8_t zeros[32] = {0};
    if (!salt || salt_length == 0) { salt = zeros; salt_length = 32; }            /* an absent salt is HashLen zero bytes */
    caldera_hmac_sha256(salt, salt_length, ikm, ikm_length, prk);
}

int caldera_hkdf_expand(const uint8_t prk[32], const void *info, size_t info_length, void *okm, size_t okm_length) {
    if (okm_length > 255u * 32u || info_length > 1024) return 0;
    uint8_t t[32], msg[32 + 1024 + 1]; size_t tlen = 0, done = 0;
    uint8_t *out = okm;
    for (uint8_t i = 1; done < okm_length; ++i) {
        size_t n = 0;
        for (size_t k = 0; k < tlen; ++k) msg[n++] = t[k];
        const uint8_t *ip = info; for (size_t k = 0; k < info_length; ++k) msg[n++] = ip[k];
        msg[n++] = i;
        caldera_hmac_sha256(prk, 32, msg, n, t); tlen = 32;
        size_t take = okm_length - done < 32 ? okm_length - done : 32;
        for (size_t k = 0; k < take; ++k) out[done + k] = t[k];
        done += take;
    }
    return 1;
}

int caldera_hkdf(const void *salt, size_t salt_length, const void *ikm, size_t ikm_length, const void *info, size_t info_length, void *okm, size_t okm_length) {
    uint8_t prk[32];
    caldera_hkdf_extract(salt, salt_length, ikm, ikm_length, prk);
    return caldera_hkdf_expand(prk, info, info_length, okm, okm_length);
}
