#include "rng_kernel.h"
#include "virtio_rng.h"
#include "timer.h"
#include "../../abi.h"
#include "../../random.h"

#define VIRT_VIRTIO_BASE 0x0a000000ULL
#define VIRT_VIRTIO_STRIDE 0x200ULL
#define SEED_BYTES 64u
#define SEED_TIMEOUT_MS 2000u

typedef struct { volatile UINT8 *base; } mmio_t;
static UINT32 mmio_read(void *ctx, UINT32 off) { return *(volatile UINT32 *)(((mmio_t *)ctx)->base + off); }
static void mmio_write(void *ctx, UINT32 off, UINT32 v) { *(volatile UINT32 *)(((mmio_t *)ctx)->base + off) = v; }
static const caldera_virtio_ops VOPS = { mmio_read, mmio_write };

static caldera_rng rng;

/* Timer jitter: the low bits of the counter around a data-dependent loop. Cheap, not trustworthy on its own (a hypervisor can make
 * it predictable), so it is only ever added as WEAK entropy and never counts towards `seeded`. */
static UINT32 jitter(UINT8 *out, UINT32 samples) {
    volatile UINT64 sink = 0;
    UINT64 prev = caldera_counter_read();
    for (UINT32 i = 0; i < samples; ++i) {
        for (UINT32 k = 0; k < 64 + (i & 15); ++k) sink += sink * 31 + k;
        UINT64 now = caldera_counter_read();
        out[i] = (UINT8)((now - prev) ^ (now >> 8));
        prev = now;
    }
    return samples;
}

/* A device that returns a constant (all zero, all 0xFF, one repeated byte) is broken or hostile: refuse its bytes. */
static int looks_constant(const UINT8 *p, UINT32 n) { for (UINT32 i = 1; i < n; ++i) if (p[i] != p[0]) return 0; return n > 1; }

int caldera_rng_kernel_init(caldera_pmm *pmm, caldera_rng_report *report) {
    caldera_rng_report rep = {0};
    caldera_rng_init(&rng);
    UINT8 j[64];
    rep.jitter_samples = jitter(j, sizeof j);
    caldera_rng_add(&rng, j, rep.jitter_samples, CALDERA_RNG_WEAK);
    UINT64 freq = caldera_counter_frequency();
    for (UINT32 slot = 0; slot < 32 && !rep.hardware; ++slot) {
        mmio_t m = { (volatile UINT8 *)(UINTN)(VIRT_VIRTIO_BASE + slot * VIRT_VIRTIO_STRIDE) };
        UINT32 id = 0;
        if (caldera_virtio_probe(&VOPS, &m, &id, 0) != 1 || id != VIRTIO_ID_RNG) continue;
        rep.device_found = 1;
        caldera_vrng vr;
        if (caldera_vrng_init(&vr, &VOPS, &m, pmm) != VRNG_OK) continue;
        UINT8 seed[SEED_BYTES];
        UINT32 have = 0;
        UINT64 t0 = caldera_counter_read(), limit = freq / 1000 * SEED_TIMEOUT_MS;
        while (have < SEED_BYTES && caldera_counter_read() - t0 < limit) {
            if (caldera_vrng_request(&vr, SEED_BYTES - have) != VRNG_OK) break;
            int r = 0; UINT32 got = 0;
            while (!(r = caldera_vrng_collect(&vr, seed + have, SEED_BYTES - have, &got)) && caldera_counter_read() - t0 < limit) {}
            if (r != 1) break;
            have += got;
        }
        caldera_vrng_shutdown(&vr);
        if (have == SEED_BYTES && !looks_constant(seed, have)) {
            caldera_rng_add(&rng, seed, have, CALDERA_RNG_STRONG);
            rep.hardware = rng.seeded; rep.hardware_bytes = have;
        }
        for (UINT32 i = 0; i < sizeof seed; ++i) ((volatile UINT8 *)seed)[i] = 0;
    }
    if (report) *report = rep;
    return rng.seeded;
}

int caldera_rng_kernel_read(void *buf, UINT64 len, UINT32 flags) {
    if (len > CALDERA_RNG_REQUEST_MAX) return CALDERA_E_INVAL;
    UINT64 t = caldera_counter_read();
    caldera_rng_add(&rng, &t, sizeof t, CALDERA_RNG_WEAK);                 /* extra weak input per call: it can only help */
    int r = caldera_rng_read(&rng, buf, len, flags & CALDERA_GRND_WEAK ? CALDERA_RNG_ALLOW_WEAK : 0);
    return r == CALDERA_RNG_E_UNSEEDED ? CALDERA_E_NORANDOM : (r < 0 ? CALDERA_E_INVAL : 0);
}

int caldera_rng_syscall(void *buf, UINT64 len, UINT32 flags) { return caldera_rng_kernel_read(buf, len, flags); }
