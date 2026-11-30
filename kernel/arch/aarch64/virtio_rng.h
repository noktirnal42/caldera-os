#ifndef CALDERA_ARM64_VIRTIO_RNG_H
#define CALDERA_ARM64_VIRTIO_RNG_H
#include "virtio.h"
/* virtio-rng (device id 4): one queue; the driver gives the device a writable buffer and the device fills it with random bytes
 * from the host. The bytes come from the host, so they are exactly as trustworthy as the host (document this wherever they are used).
 * Polled, one request at a time. The DMA buffer is wiped as soon as the bytes are copied out. */
#define VRNG_OK 0
#define VRNG_E_ARG (-1)
#define VRNG_E_DEVICE (-2)
#define VRNG_E_BUSY (-3)
#define VRNG_E_BADLEN (-4)    /* the device claimed more bytes than it was given room for: its data is discarded */
#define VRNG_MAX_REQUEST 256u
typedef struct {
    caldera_virtio_dev dev;
    caldera_virtq q;
    caldera_pmm *pmm;
    UINT64 buf;           /* one page of DMA memory */
    UINT32 pending;       /* bytes requested and not yet collected (0: idle) */
    int ready;
} caldera_vrng;
int caldera_vrng_init(caldera_vrng *r, const caldera_virtio_ops *ops, void *ctx, caldera_pmm *pmm);
void caldera_vrng_shutdown(caldera_vrng *r);
/* Ask for `length` bytes (1..VRNG_MAX_REQUEST). VRNG_E_BUSY if a request is already outstanding. */
int caldera_vrng_request(caldera_vrng *r, UINT32 length);
/* 1: the request finished and `*got` bytes (never more than requested, possibly fewer: devices may return partial data) were copied to out;
 * 0: still pending; negative: VRNG_E_*. */
int caldera_vrng_collect(caldera_vrng *r, UINT8 *out, UINT32 capacity, UINT32 *got);
#endif
