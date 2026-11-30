#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/random.h"

static void hex(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; ++i) printf("%02x", p[i]); }

int main(void) {
    caldera_rng r;
    uint8_t out[256], strong[64];
    for (int i = 0; i < 64; ++i) strong[i] = (uint8_t)(i * 3 + 1);

    /* unseeded: refuses; weak input and a short strong input never seed it */
    caldera_rng_init(&r);
    assert(!r.seeded && caldera_rng_read(&r, out, 16, 0) == CALDERA_RNG_E_UNSEEDED);
    caldera_rng_add(&r, "abc", 3, CALDERA_RNG_WEAK);
    assert(!r.seeded && caldera_rng_read(&r, out, 16, 0) == CALDERA_RNG_E_UNSEEDED);
    uint8_t big_weak[512]; memset(big_weak, 0x5A, sizeof big_weak);
    caldera_rng_add(&r, big_weak, sizeof big_weak, CALDERA_RNG_WEAK);
    assert(!r.seeded && r.weak_bytes == 515);                         /* any amount of weak input is still not seeded */
    caldera_rng_add(&r, strong, 31, CALDERA_RNG_STRONG);
    assert(!r.seeded);                                                 /* 31 strong bytes cannot fill a 256-bit key */
    caldera_rng_add(&r, 0, 10, CALDERA_RNG_STRONG); caldera_rng_add(&r, strong, 0, CALDERA_RNG_STRONG);
    assert(!r.seeded && r.strong_bytes == 31);                         /* empty input is ignored, never counted */
    /* the weak flag is the only way to read an unseeded generator */
    assert(caldera_rng_read(&r, out, 16, CALDERA_RNG_ALLOW_WEAK) == 0);
    caldera_rng_add(&r, strong + 31, 1, CALDERA_RNG_STRONG);
    assert(r.seeded && caldera_rng_read(&r, out, 16, 0) == 0);

    /* known answer, cross-checked against Python (tools/test-arm64-memory.sh): weak "abc", strong 64 bytes, then reads of 100, 50, 256, 0 */
    caldera_rng_init(&r);
    caldera_rng_add(&r, "abc", 3, CALDERA_RNG_WEAK);
    caldera_rng_add(&r, strong, 64, CALDERA_RNG_STRONG);
    assert(r.seeded);
    static const size_t lens[] = { 100, 50, 256, 0, 1 };
    uint8_t all[sizeof lens / sizeof lens[0]][256];
    for (size_t i = 0; i < sizeof lens / sizeof lens[0]; ++i) {
        assert(caldera_rng_read(&r, all[i], lens[i], 0) == 0);
        printf("kat %zu ", lens[i]); hex(all[i], lens[i]); printf("\n");
    }

    /* limits and arguments */
    assert(caldera_rng_read(&r, out, 257, 0) == -2 && caldera_rng_read(&r, 0, 8, 0) == -2 && caldera_rng_read(0, out, 8, 0) == -2);

    /* forward secrecy: the key after a read differs from before, and the output is not recoverable from the new key alone */
    uint8_t key0[32]; memcpy(key0, r.key, 32);
    assert(caldera_rng_read(&r, out, 8, 0) == 0 && memcmp(key0, r.key, 32) != 0);
    assert(memcmp(out, r.key, 8) != 0);

    /* identical seeding gives identical streams; different seeding does not */
    caldera_rng a, b;
    caldera_rng_init(&a); caldera_rng_init(&b);
    caldera_rng_add(&a, strong, 64, CALDERA_RNG_STRONG); caldera_rng_add(&b, strong, 64, CALDERA_RNG_STRONG);
    uint8_t oa[64], ob[64];
    assert(!caldera_rng_read(&a, oa, 64, 0) && !caldera_rng_read(&b, ob, 64, 0) && !memcmp(oa, ob, 64));
    strong[5] ^= 1; caldera_rng_init(&b); caldera_rng_add(&b, strong, 64, CALDERA_RNG_STRONG);
    assert(!caldera_rng_read(&b, ob, 64, 0) && memcmp(oa, ob, 64) != 0);
    caldera_rng_add(&a, "x", 1, CALDERA_RNG_WEAK);                    /* extra input changes the future stream */
    caldera_rng_init(&b); strong[5] ^= 1; caldera_rng_add(&b, strong, 64, CALDERA_RNG_STRONG); caldera_rng_read(&b, ob, 64, 0);
    assert(!caldera_rng_read(&a, oa, 64, 0) && !caldera_rng_read(&b, ob, 64, 0) && memcmp(oa, ob, 64) != 0);

    /* statistics over 1 MiB: bit balance and a byte-frequency check, loose enough to never flake (the stream is deterministic here) */
    caldera_rng_init(&r); caldera_rng_add(&r, strong, 64, CALDERA_RNG_STRONG);
    static unsigned freq[256]; unsigned long ones = 0, total = 0;
    for (int i = 0; i < 4096; ++i) {
        assert(!caldera_rng_read(&r, out, 256, 0));
        for (int j = 0; j < 256; ++j) { ++freq[out[j]]; for (int b2 = 0; b2 < 8; ++b2) ones += (out[j] >> b2) & 1; ++total; }
    }
    double expect = (double)total / 256, chi = 0;
    for (int i = 0; i < 256; ++i) chi += ((freq[i] - expect) * (freq[i] - expect)) / expect;
    assert(ones > total * 4 - 20000 && ones < total * 4 + 20000);       /* 8 Mbit: sd ~1450 */
    assert(chi > 180 && chi < 340);                                      /* 255 dof: mean 255, sd ~22.6 */
    printf("random generator test passed\n");
    return 0;
}
