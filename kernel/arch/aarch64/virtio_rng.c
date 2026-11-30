#include "virtio_rng.h"

static void wipe(volatile UINT8 *p, UINT32 n) { while (n--) *p++ = 0; }

int caldera_vrng_init(caldera_vrng *r, const caldera_virtio_ops *ops, void *ctx, caldera_pmm *pmm) {
    if (!r || !ops || !pmm) return VRNG_E_ARG;
    UINT8 *z = (UINT8 *)r;
    for (UINT64 i = 0; i < sizeof *r; ++i) z[i] = 0;
    r->pmm = pmm;
    if (!caldera_virtio_begin(&r->dev, ops, ctx, 0)) return VRNG_E_DEVICE;
    if (r->dev.device_id != VIRTIO_ID_RNG) { caldera_virtio_reset(&r->dev); return VRNG_E_DEVICE; }
    r->buf = caldera_pmm_alloc_contiguous(pmm, 1);
    if (!r->buf || !caldera_virtq_init(&r->q, &r->dev, 0, 8, pmm) || !caldera_virtio_driver_ok(&r->dev)) {
        caldera_virtio_reset(&r->dev);
        caldera_virtq_destroy(&r->q);
        if (r->buf) caldera_pmm_free_range(pmm, r->buf, 1);
        r->buf = 0;
        return VRNG_E_DEVICE;
    }
    r->ready = 1;
    return VRNG_OK;
}

void caldera_vrng_shutdown(caldera_vrng *r) {
    if (!r || !r->ready) return;
    caldera_virtio_reset(&r->dev);                      /* the device stops writing to the buffer before it is freed */
    caldera_virtq_destroy(&r->q);
    wipe((volatile UINT8 *)(UINTN)r->buf, 4096);
    caldera_pmm_free_range(r->pmm, r->buf, 1);
    r->buf = 0; r->ready = 0; r->pending = 0;
}

int caldera_vrng_request(caldera_vrng *r, UINT32 length) {
    if (!r || !r->ready || length == 0 || length > VRNG_MAX_REQUEST) return VRNG_E_ARG;
    if (r->pending) return VRNG_E_BUSY;
    wipe((volatile UINT8 *)(UINTN)r->buf, VRNG_MAX_REQUEST);
    caldera_virtq_seg seg = { r->buf, length, 1 };
    if (caldera_virtq_add(&r->q, &seg, 1) < 0) return VRNG_E_DEVICE;
    r->pending = length;
    caldera_virtq_kick(&r->q);
    return VRNG_OK;
}

int caldera_vrng_collect(caldera_vrng *r, UINT8 *out, UINT32 capacity, UINT32 *got) {
    if (!r || !r->ready || !out || !got) return VRNG_E_ARG;
    if (!r->pending) return VRNG_E_ARG;
    UINT32 head, written;
    if (!caldera_virtq_poll(&r->q, &head, &written)) return 0;
    UINT32 asked = r->pending;
    r->pending = 0;
    if (written > asked || written > capacity) { wipe((volatile UINT8 *)(UINTN)r->buf, VRNG_MAX_REQUEST); return VRNG_E_BADLEN; }
    const volatile UINT8 *p = (const volatile UINT8 *)(UINTN)r->buf;
    for (UINT32 i = 0; i < written; ++i) out[i] = p[i];
    wipe((volatile UINT8 *)(UINTN)r->buf, VRNG_MAX_REQUEST);
    *got = written;
    return 1;
}
