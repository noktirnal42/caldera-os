#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/arch/aarch64/virtio_rng.h"

/* A software virtio-rng: one queue; fills the driver's buffer with a counter pattern when told to, honouring options that model bad devices. */
typedef struct {
    UINT32 version, device_id; UINT64 features, drv_features;
    UINT32 status, dev_sel, drv_sel;
    struct { UINT32 max, num, ready; UINT64 desc, avail, used; UINT16 last_avail, used_idx; } q;
    UINT8 next; UINT32 partial; int overclaim, stall, bytes_filled_total;
    UINT64 protocol_errors;
} fake_t;
static UINT32 f_read(void *c, UINT32 off) {
    fake_t *f = c;
    switch (off) {
    case VIRTIO_REG_MAGIC: return VIRTIO_MMIO_MAGIC;
    case VIRTIO_REG_VERSION: return f->version;
    case VIRTIO_REG_DEVICE_ID: return f->device_id;
    case VIRTIO_REG_DEVICE_FEATURES: return (UINT32)(f->dev_sel ? f->features >> 32 : f->features);
    case VIRTIO_REG_QUEUE_NUM_MAX: return f->q.max;
    case VIRTIO_REG_QUEUE_READY: return f->q.ready;
    case VIRTIO_REG_STATUS: return f->status;
    default: return 0;
    }
}
static void serve(fake_t *f) {
    if (f->stall) return;
    UINT16 aidx; memcpy(&aidx, (UINT8 *)(UINTN)(f->q.avail + 2), 2);
    while (f->q.last_avail != aidx) {
        UINT16 head; memcpy(&head, (UINT8 *)(UINTN)(f->q.avail + 4 + 2u * (f->q.last_avail % f->q.num)), 2);
        ++f->q.last_avail;
        UINT8 *d = (UINT8 *)(UINTN)(f->q.desc + 16u * head);
        UINT64 addr; UINT32 len; UINT16 flags; memcpy(&addr, d, 8); memcpy(&len, d + 8, 4); memcpy(&flags, d + 12, 2);
        if (!(flags & VIRTIO_DESC_F_WRITE) || (flags & VIRTIO_DESC_F_NEXT)) ++f->protocol_errors;
        UINT32 n = f->partial && len > f->partial ? (UINT32)f->partial : len;
        for (UINT32 i = 0; i < n; ++i) ((UINT8 *)(UINTN)addr)[i] = f->next++;
        f->bytes_filled_total += (int)n;
        UINT32 claim = f->overclaim ? len + 40 : n;
        UINT8 *used = (UINT8 *)(UINTN)f->q.used; UINT16 u = f->q.used_idx; UINT32 id = head;
        memcpy(used + 4 + 8u * (u % f->q.num), &id, 4); memcpy(used + 8 + 8u * (u % f->q.num), &claim, 4);
        __sync_synchronize(); f->q.used_idx = (UINT16)(u + 1); memcpy(used + 2, &f->q.used_idx, 2);
    }
}
static void f_write(void *c, UINT32 off, UINT32 v) {
    fake_t *f = c;
    switch (off) {
    case VIRTIO_REG_DEVICE_FEATURES_SEL: f->dev_sel = v; break;
    case VIRTIO_REG_DRIVER_FEATURES_SEL: f->drv_sel = v; break;
    case VIRTIO_REG_DRIVER_FEATURES: if (f->drv_sel) f->drv_features = (f->drv_features & 0xFFFFFFFFull) | (UINT64)v << 32; else f->drv_features = (f->drv_features & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_SEL: break;
    case VIRTIO_REG_QUEUE_NUM: f->q.num = v; break;
    case VIRTIO_REG_QUEUE_READY: f->q.ready = v; break;
    case VIRTIO_REG_QUEUE_DESC_LOW: f->q.desc = (f->q.desc & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_DESC_HIGH: f->q.desc = (f->q.desc & 0xFFFFFFFFull) | (UINT64)v << 32; break;
    case VIRTIO_REG_QUEUE_DRIVER_LOW: f->q.avail = (f->q.avail & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_DRIVER_HIGH: f->q.avail = (f->q.avail & 0xFFFFFFFFull) | (UINT64)v << 32; break;
    case VIRTIO_REG_QUEUE_DEVICE_LOW: f->q.used = (f->q.used & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_DEVICE_HIGH: f->q.used = (f->q.used & 0xFFFFFFFFull) | (UINT64)v << 32; break;
    case VIRTIO_REG_STATUS:
        if (v == 0) { f->status = 0; f->q.ready = 0; f->q.last_avail = 0; f->q.used_idx = 0; break; }
        if ((v & VIRTIO_STATUS_FEATURES_OK) && !(f->drv_features & VIRTIO_F_VERSION_1)) v &= ~VIRTIO_STATUS_FEATURES_OK;
        f->status = v; break;
    case VIRTIO_REG_QUEUE_NOTIFY: if (v == 0 && f->q.ready) serve(f); break;
    default: break;
    }
}
static const caldera_virtio_ops OPS = { f_read, f_write };

#define PAGES 64ULL
int main(void) {
    char *mem = aligned_alloc(4096, PAGES * 4096);
    UINT64 base = (UINT64)(UINTN)mem; caldera_pmm pmm;
    assert(caldera_pmm_init(&pmm, base, base + PAGES * 4096));
    UINT64 free0 = caldera_pmm_free_count(&pmm);
    fake_t *f = calloc(1, sizeof *f); caldera_vrng r;
    f->version = 2; f->device_id = VIRTIO_ID_RNG; f->features = VIRTIO_F_VERSION_1; f->q.max = 8;

    assert(caldera_vrng_init(0, &OPS, f, &pmm) == VRNG_E_ARG && caldera_vrng_init(&r, 0, f, &pmm) == VRNG_E_ARG && caldera_vrng_init(&r, &OPS, f, 0) == VRNG_E_ARG);
    f->device_id = VIRTIO_ID_NET; assert(caldera_vrng_init(&r, &OPS, f, &pmm) == VRNG_E_DEVICE && f->status == 0);   /* wrong device */
    f->device_id = VIRTIO_ID_RNG; f->features = 0; assert(caldera_vrng_init(&r, &OPS, f, &pmm) == VRNG_E_DEVICE);   /* no VERSION_1 */
    f->features = VIRTIO_F_VERSION_1; f->q.max = 0; assert(caldera_vrng_init(&r, &OPS, f, &pmm) == VRNG_E_DEVICE);  /* no queue */
    assert(caldera_pmm_free_count(&pmm) == free0);                       /* failed inits leak nothing */
    f->q.max = 8; assert(caldera_vrng_init(&r, &OPS, f, &pmm) == VRNG_OK && (f->status & VIRTIO_STATUS_DRIVER_OK));

    UINT8 out[300]; UINT32 got = 0;
    assert(caldera_vrng_request(&r, 0) == VRNG_E_ARG && caldera_vrng_request(&r, 257) == VRNG_E_ARG);
    assert(caldera_vrng_collect(&r, out, sizeof out, &got) == VRNG_E_ARG);      /* nothing requested */
    assert(caldera_vrng_request(&r, 64) == VRNG_OK && caldera_vrng_request(&r, 8) == VRNG_E_BUSY);
    assert(caldera_vrng_collect(&r, out, sizeof out, &got) == 1 && got == 64);
    for (int i = 0; i < 64; ++i) assert(out[i] == i);
    assert(f->protocol_errors == 0);
    /* the DMA buffer is wiped after collection */
    assert(*(volatile UINT8 *)(UINTN)r.buf == 0 && *(volatile UINT8 *)(UINTN)(r.buf + 63) == 0);

    /* partial fill: the driver reports what it got and the caller can ask again */
    f->partial = 20; assert(caldera_vrng_request(&r, 64) == VRNG_OK && caldera_vrng_collect(&r, out, sizeof out, &got) == 1 && got == 20);
    f->partial = 0;
    /* a request the device has not answered stays pending and does not block */
    f->stall = 1; assert(caldera_vrng_request(&r, 16) == VRNG_OK);
    assert(caldera_vrng_collect(&r, out, sizeof out, &got) == 0 && caldera_vrng_collect(&r, out, sizeof out, &got) == 0);
    f->stall = 0; serve(f); assert(caldera_vrng_collect(&r, out, sizeof out, &got) == 1 && got == 16);
    /* a device that claims more than it was given room for is rejected and nothing is copied out */
    f->overclaim = 1; memset(out, 0xEE, sizeof out);
    assert(caldera_vrng_request(&r, 16) == VRNG_OK && caldera_vrng_collect(&r, out, sizeof out, &got) == VRNG_E_BADLEN);
    for (int i = 0; i < 16; ++i) assert(out[i] == 0xEE);
    f->overclaim = 0;
    /* the caller's buffer limit is honoured too */
    assert(caldera_vrng_request(&r, 64) == VRNG_OK && caldera_vrng_collect(&r, out, 8, &got) == VRNG_E_BADLEN);
    assert(caldera_vrng_request(&r, 16) == VRNG_OK && caldera_vrng_collect(&r, out, sizeof out, &got) == 1);   /* still usable afterwards */

    caldera_vrng_shutdown(&r); caldera_vrng_shutdown(&r);
    assert(f->status == 0 && caldera_pmm_free_count(&pmm) == free0);
    assert(caldera_vrng_request(&r, 8) == VRNG_E_ARG);                    /* shut down: refused, no crash */
    printf("virtio-rng driver test passed\n");
    free(f); free(mem);
    return 0;
}
