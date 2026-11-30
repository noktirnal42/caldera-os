#include "random.h"
#include "crypto/sha256.h"
#include "crypto/chacha20poly1305.h"

static void wipe(void *p, size_t n) { volatile uint8_t *v = p; while (n--) *v++ = 0; }

void caldera_rng_init(caldera_rng *r) { wipe(r, sizeof *r); }

void caldera_rng_add(caldera_rng *r, const void *data, size_t length, int strong) {
    if (!r || !data || length == 0) return;
    static const char tag[] = "caldera-rng-v1";
    caldera_sha256_ctx c;
    uint8_t d[CALDERA_SHA256_BYTES];
    caldera_sha256_init(&c);
    caldera_sha256_update(&c, tag, sizeof tag - 1);
    caldera_sha256_update(&c, r->key, sizeof r->key);
    caldera_sha256_update(&c, data, length);
    caldera_sha256_final(&c, d);
    for (size_t i = 0; i < 32; ++i) r->key[i] = d[i];
    wipe(d, sizeof d); wipe(&c, sizeof c);
    if (strong) { r->strong_bytes += length; if (r->strong_bytes >= 32) r->seeded = 1; }   /* fewer than 32 strong bytes cannot fill a 256-bit key */
    else r->weak_bytes += length;
}

int caldera_rng_read(caldera_rng *r, void *out, size_t length, unsigned flags) {
    if (!r || !out) return -2;
    if (length > CALDERA_RNG_REQUEST_MAX) return -2;
    if (!r->seeded && !(flags & CALDERA_RNG_ALLOW_WEAK)) return CALDERA_RNG_E_UNSEEDED;
    /* One ChaCha20 stream under the current key: the first 32 bytes replace the key (so the old one is gone: forward secrecy),
     * the rest is the output. The nonce carries a request counter. */
    uint8_t zero[32 + CALDERA_RNG_REQUEST_MAX], stream[32 + CALDERA_RNG_REQUEST_MAX], nonce[12] = {0};
    for (size_t i = 0; i < sizeof zero; ++i) zero[i] = 0;
    for (int i = 0; i < 8; ++i) nonce[4 + i] = (uint8_t)(r->counter >> (8 * i));
    ++r->counter;
    caldera_chacha20_xor(r->key, 0, nonce, zero, stream, 32 + length);
    for (size_t i = 0; i < 32; ++i) r->key[i] = stream[i];
    uint8_t *o = out;
    for (size_t i = 0; i < length; ++i) o[i] = stream[32 + i];
    wipe(stream, sizeof stream);
    r->generated += length;
    return 0;
}
