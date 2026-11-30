#include "virtio_input.h"

enum { CFG_ID_NAME = 1, CFG_EV_BITS = 0x11, CFG_ABS_INFO = 0x12, EV_ABS_TYPE = 3, CFG_DATA = 8 };

static UINT32 cfg_size(caldera_vinput *d, UINT32 select, UINT32 subsel) {
    d->dev.ops->write(d->dev.ctx, VIRTIO_REG_CONFIG, select | (subsel << 8));
    return (d->dev.ops->read(d->dev.ctx, VIRTIO_REG_CONFIG) >> 16) & 0xFF;
}
static UINT32 cfg_word(caldera_vinput *d, UINT32 index) { return d->dev.ops->read(d->dev.ctx, VIRTIO_REG_CONFIG + CFG_DATA + 4 * index); }

static int post(caldera_vinput *d, UINT32 slot) {
    caldera_virtq_seg seg = { d->buf + 8ULL * slot, 8, 1 };
    int head = caldera_virtq_add(&d->q, &seg, 1);
    if (head < 0 || head > 255) return 0;
    d->slot_of[head] = (UINT8)slot;
    return 1;
}

int caldera_vinput_init(caldera_vinput *d, const caldera_virtio_ops *ops, void *ctx, caldera_pmm *pmm) {
    if (!d || !ops || !pmm) return VINPUT_E_ARG;
    UINT8 *z = (UINT8 *)d;
    for (UINT64 i = 0; i < sizeof *d; ++i) z[i] = 0;
    d->pmm = pmm;
    if (!caldera_virtio_begin(&d->dev, ops, ctx, 0)) return VINPUT_E_DEVICE;
    if (d->dev.device_id != VIRTIO_ID_INPUT) { caldera_virtio_reset(&d->dev); return VINPUT_E_DEVICE; }
    d->buf = caldera_pmm_alloc_contiguous(pmm, 1);
    if (!d->buf || !caldera_virtq_init(&d->q, &d->dev, 0, VINPUT_QUEUE_SIZE, pmm) || d->q.size > 256) {
        caldera_virtio_reset(&d->dev);
        caldera_virtq_destroy(&d->q);
        if (d->buf) caldera_pmm_free_range(pmm, d->buf, 1);
        d->buf = 0;
        return VINPUT_E_DEVICE;
    }
    UINT8 *b = (UINT8 *)(UINTN)d->buf;
    for (UINT32 i = 0; i < 4096; ++i) b[i] = 0;
    UINT32 n = d->q.size < VINPUT_QUEUE_SIZE ? d->q.size : VINPUT_QUEUE_SIZE;
    for (UINT32 s = 0; s < n; ++s) if (!post(d, s)) { n = s; break; }
    /* what is this device? */
    UINT32 len = cfg_size(d, CFG_ID_NAME, 0);
    for (UINT32 i = 0; i < len && i < sizeof d->name - 1; ++i) d->name[i] = (char)((cfg_word(d, i / 4) >> (8 * (i % 4))) & 0xFF);
    if (cfg_size(d, CFG_EV_BITS, EV_ABS_TYPE) > 0) {
        for (UINT32 axis = 0; axis < 2; ++axis)
            if (cfg_size(d, CFG_ABS_INFO, axis) >= 8) { d->abs_min[axis] = (int)cfg_word(d, 0); d->abs_max[axis] = (int)cfg_word(d, 1); }
        d->has_abs = d->abs_max[0] > d->abs_min[0] && d->abs_max[1] > d->abs_min[1];
    }
    if (n == 0 || !caldera_virtio_driver_ok(&d->dev)) {
        caldera_virtio_reset(&d->dev); caldera_virtq_destroy(&d->q); caldera_pmm_free_range(pmm, d->buf, 1); d->buf = 0;
        return VINPUT_E_DEVICE;
    }
    caldera_virtq_kick(&d->q);
    d->ready = 1;
    return VINPUT_OK;
}

void caldera_vinput_shutdown(caldera_vinput *d) {
    if (!d || !d->ready) return;
    caldera_virtio_reset(&d->dev);                      /* the device stops writing before the buffers go */
    caldera_virtq_destroy(&d->q);
    caldera_pmm_free_range(d->pmm, d->buf, 1);
    d->buf = 0; d->ready = 0;
}

int caldera_vinput_poll(caldera_vinput *d, UINT16 *type, UINT16 *code, int *value) {
    if (!d || !d->ready || !type || !code || !value) return VINPUT_E_ARG;
    UINT32 head, written;
    while (caldera_virtq_poll(&d->q, &head, &written)) {
        if (head > 255) { ++d->bad_events; continue; }
        UINT32 slot = d->slot_of[head];
        const volatile UINT8 *p = (const volatile UINT8 *)(UINTN)(d->buf + 8ULL * slot);
        UINT16 t = (UINT16)(p[0] | (p[1] << 8)), c = (UINT16)(p[2] | (p[3] << 8));
        int v = (int)((UINT32)p[4] | ((UINT32)p[5] << 8) | ((UINT32)p[6] << 16) | ((UINT32)p[7] << 24));
        int good = written == 8;
        if (post(d, slot)) caldera_virtq_kick(&d->q);
        if (!good) { ++d->bad_events; continue; }
        *type = t; *code = c; *value = v;
        return 1;
    }
    return 0;
}
