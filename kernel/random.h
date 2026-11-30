#ifndef CALDERA_RANDOM_H
#define CALDERA_RANDOM_H
#include <stddef.h>
#include <stdint.h>
/* Kernel random generator: a ChaCha20 "fast key erasure" DRBG (the construction OpenBSD's arc4random and Linux's getrandom use).
 * Freestanding and portable, so host tests exercise exactly the kernel code.
 *
 * Entropy comes in two grades, and they are never confused:
 *   STRONG - bytes from a hardware or host random device (virtio-rng). Only STRONG input makes the generator `seeded`.
 *   WEAK   - timer jitter and similar. Mixed in (it cannot hurt) but it NEVER makes the generator seeded.
 * caldera_rng_read refuses (CALDERA_RNG_E_UNSEEDED) until a STRONG seed has arrived, unless the caller passes CALDERA_RNG_ALLOW_WEAK,
 * which is for non-secret uses (hash-table seeds, jitter-free tests). Keys must never pass that flag. */
#define CALDERA_RNG_STRONG 1
#define CALDERA_RNG_WEAK 0
#define CALDERA_RNG_ALLOW_WEAK 1u
#define CALDERA_RNG_E_UNSEEDED (-1)
#define CALDERA_RNG_REQUEST_MAX 256u      /* one read returns at most this many bytes */
typedef struct {
    uint8_t key[32];
    uint64_t counter;      /* mixed into every generation so two reads never share a stream even if the key were somehow equal */
    int seeded;            /* a STRONG seed has been mixed in */
    uint64_t strong_bytes, weak_bytes, generated;
} caldera_rng;
void caldera_rng_init(caldera_rng *r);                        /* all zero state, unseeded */
/* key = SHA-256("caldera-rng-v1" || key || data). Zero-length input is ignored (it must not mark the generator seeded). */
void caldera_rng_add(caldera_rng *r, const void *data, size_t length, int strong);
/* 0 on success (out filled with `length` <= CALDERA_RNG_REQUEST_MAX bytes); CALDERA_RNG_E_UNSEEDED if no strong seed and the weak flag is clear; -2 if too long. */
int caldera_rng_read(caldera_rng *r, void *out, size_t length, unsigned flags);
#endif
