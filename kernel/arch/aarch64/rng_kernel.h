#ifndef CALDERA_ARM64_RNG_KERNEL_H
#define CALDERA_ARM64_RNG_KERNEL_H
#include "pmm.h"
/* The kernel's one random generator (kernel/random.c) plus its entropy sources on AArch64: virtio-rng (STRONG) and timer jitter (WEAK).
 * caldera_rng_kernel_init runs once at boot after the page allocator exists. */
typedef struct {
    int hardware;               /* a virtio-rng device was found and delivered a seed */
    UINT32 hardware_bytes;      /* bytes taken from it */
    UINT32 jitter_samples;      /* counter readings mixed in as WEAK entropy */
    int device_found;           /* a virtio-rng transport existed (even if it failed health checks) */
} caldera_rng_report;
/* Returns 1 if the generator is seeded from the hardware source; 0 if only jitter is available (reads then fail without the weak flag). */
int caldera_rng_kernel_init(caldera_pmm *pmm, caldera_rng_report *report);
/* getrandom for the syscall layer: CALDERA_E_NORANDOM if unseeded and CALDERA_GRND_WEAK is clear. */
int caldera_rng_syscall(void *buf, UINT64 len, UINT32 flags);
/* In-kernel use (same rules). */
int caldera_rng_kernel_read(void *buf, UINT64 len, UINT32 flags);
#endif
