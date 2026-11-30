#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/arch/aarch64/virtio_input.h"

/* A software virtio-input device: a configuration space that answers select/subsel like the spec says, and an event list it delivers into the driver's buffers. */
typedef struct { UINT16 type, code; int value; UINT32 claim_len; } ev_t;
typedef struct {
    UINT32 version, device_id; UINT64 features, drv_features;
    UINT32 status, dev_sel, drv_sel;
    struct { UINT32 max, num, ready; UINT64 desc, avail, used; UINT16 last_avail, used_idx; } q;
    UINT8 cfg_select, cfg_subsel; const char *name; int has_abs; int absmin[2], absmax[2];
    ev_t pending[512]; int npend, delivered;
    UINT64 protocol_errors, notifies;
} fake_t;
static UINT32 cfg_bytes(fake_t *f, UINT8 *out) {                                  /* the union at config offset 8, and its size */
    memset(out, 0, 128);
    if (f->cfg_select == 1) { UINT32 n = (UINT32)strlen(f->name); memcpy(out, f->name, n); return n; }
    if (f->cfg_select == 0x11 && f->cfg_subsel == 3) return f->has_abs ? 1 : 0;
    if (f->cfg_select == 0x11 && f->cfg_subsel == 1) return 8;
    if (f->cfg_select == 0x12 && f->has_abs && f->cfg_subsel < 2) { memcpy(out, &f->absmin[f->cfg_subsel], 4); memcpy(out + 4, &f->absmax[f->cfg_subsel], 4); return 20; }
    return 0;
}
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
    default:
        if (off >= VIRTIO_REG_CONFIG) {
            UINT8 d[128]; UINT32 size = cfg_bytes(f, d), rel = off - VIRTIO_REG_CONFIG; UINT32 v = 0;
            if (rel == 0) return f->cfg_select | ((UINT32)f->cfg_subsel << 8) | (size << 16);
            if (rel >= 8 && rel + 4 <= 8 + 128) memcpy(&v, d + (rel - 8), 4);
            return v;
        }
        return 0;
    }
}
static void serve(fake_t *f) {
    if (!f->q.ready) return;
    UINT16 aidx; memcpy(&aidx, (UINT8 *)(UINTN)(f->q.avail + 2), 2);
    while (f->q.last_avail != aidx && f->delivered < f->npend) {
        UINT16 head; memcpy(&head, (UINT8 *)(UINTN)(f->q.avail + 4 + 2u * (f->q.last_avail % f->q.num)), 2);
        ++f->q.last_avail;
        UINT8 *d = (UINT8 *)(UINTN)(f->q.desc + 16u * head);
        UINT64 addr; UINT32 len; UINT16 flags; memcpy(&addr, d, 8); memcpy(&len, d + 8, 4); memcpy(&flags, d + 12, 2);
        if (!(flags & VIRTIO_DESC_F_WRITE) || (flags & VIRTIO_DESC_F_NEXT) || len != 8) ++f->protocol_errors;
        ev_t e = f->pending[f->delivered++];
        UINT8 *p = (UINT8 *)(UINTN)addr; memcpy(p, &e.type, 2); memcpy(p + 2, &e.code, 2); memcpy(p + 4, &e.value, 4);
        UINT32 claim = e.claim_len ? e.claim_len : 8;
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
    case VIRTIO_REG_QUEUE_NOTIFY: if (v == 0) { ++f->notifies; serve(f); } break;
    default:
        if (off == VIRTIO_REG_CONFIG) { f->cfg_select = (UINT8)v; f->cfg_subsel = (UINT8)(v >> 8); }
        break;
    }
}
static const caldera_virtio_ops OPS = { f_read, f_write };
static void push(fake_t *f, UINT16 t, UINT16 c, int v) { f->pending[f->npend++] = (ev_t){ t, c, v, 0 }; }

#define PAGES 64ULL
int main(void) {
    char *mem = aligned_alloc(4096, PAGES * 4096);
    UINT64 base = (UINT64)(UINTN)mem; caldera_pmm pmm;
    assert(caldera_pmm_init(&pmm, base, base + PAGES * 4096));
    UINT64 free0 = caldera_pmm_free_count(&pmm);
    fake_t *f = calloc(1, sizeof *f); caldera_vinput d;
    f->version = 2; f->device_id = VIRTIO_ID_INPUT; f->features = VIRTIO_F_VERSION_1; f->q.max = 64; f->name = "QEMU Virtio Tablet";
    f->has_abs = 1; f->absmin[0] = f->absmin[1] = 0; f->absmax[0] = f->absmax[1] = 32767;

    assert(caldera_vinput_init(0, &OPS, f, &pmm) == VINPUT_E_ARG && caldera_vinput_init(&d, 0, f, &pmm) == VINPUT_E_ARG && caldera_vinput_init(&d, &OPS, f, 0) == VINPUT_E_ARG);
    f->device_id = VIRTIO_ID_RNG; assert(caldera_vinput_init(&d, &OPS, f, &pmm) == VINPUT_E_DEVICE && f->status == 0);        /* a different device */
    f->device_id = VIRTIO_ID_INPUT; f->features = 0; assert(caldera_vinput_init(&d, &OPS, f, &pmm) == VINPUT_E_DEVICE);        /* no VERSION_1 */
    f->features = VIRTIO_F_VERSION_1; f->q.max = 0; assert(caldera_vinput_init(&d, &OPS, f, &pmm) == VINPUT_E_DEVICE);
    assert(caldera_pmm_free_count(&pmm) == free0);                                                                                /* failed inits leak nothing */
    f->q.max = 64;
    assert(caldera_vinput_init(&d, &OPS, f, &pmm) == VINPUT_OK && (f->status & VIRTIO_STATUS_DRIVER_OK));
    assert(strcmp(d.name, "QEMU Virtio Tablet") == 0 && d.has_abs && d.abs_min[0] == 0 && d.abs_max[0] == 32767 && d.abs_max[1] == 32767);
    assert(f->notifies >= 1);                                                                                                   /* the device was told buffers are available */

    UINT16 t, c; int v;
    assert(caldera_vinput_poll(&d, &t, &c, &v) == 0);                                                                           /* nothing yet */
    push(f, 3, 0, 1234); push(f, 3, 1, 5678); push(f, 1, 0x110, 1); push(f, 0, 0, 0); push(f, 2, 8, -1);
    serve(f);
    assert(caldera_vinput_poll(&d, &t, &c, &v) == 1 && t == 3 && c == 0 && v == 1234);
    assert(caldera_vinput_poll(&d, &t, &c, &v) == 1 && t == 3 && c == 1 && v == 5678);
    assert(caldera_vinput_poll(&d, &t, &c, &v) == 1 && t == 1 && c == 0x110 && v == 1);
    assert(caldera_vinput_poll(&d, &t, &c, &v) == 1 && t == 0 && c == 0 && v == 0);
    assert(caldera_vinput_poll(&d, &t, &c, &v) == 1 && t == 2 && c == 8 && v == -1);                                             /* negative values survive */
    assert(caldera_vinput_poll(&d, &t, &c, &v) == 0 && f->protocol_errors == 0);
    /* a long stream: every event arrives, in order, with the buffers recycled (many times the queue size) */
    f->npend = f->delivered = 0;
    for (int i = 0; i < 500; ++i) push(f, (UINT16)(i % 4), (UINT16)(i * 7), i * 100003 - 20000);
    int got = 0;
    for (int round = 0; round < 40 && got < 500; ++round) {
        serve(f);
        while (caldera_vinput_poll(&d, &t, &c, &v) == 1) { assert(t == got % 4 && c == (UINT16)(got * 7) && v == got * 100003 - 20000); ++got; }
    }
    assert(got == 500 && f->protocol_errors == 0);
    /* a device that claims the wrong length is counted and its event dropped; the driver keeps working */
    f->npend = f->delivered = 0; push(f, 1, 30, 1); f->pending[0].claim_len = 5; push(f, 1, 31, 1);
    serve(f); assert(caldera_vinput_poll(&d, &t, &c, &v) == 1 && c == 31 && d.bad_events == 1);
    assert(caldera_vinput_poll(&d, &t, &c, &v) == 0);
    assert(caldera_vinput_poll(&d, 0, &c, &v) == VINPUT_E_ARG);

    caldera_vinput_shutdown(&d); caldera_vinput_shutdown(&d);
    assert(f->status == 0 && caldera_pmm_free_count(&pmm) == free0);
    assert(caldera_vinput_poll(&d, &t, &c, &v) == VINPUT_E_ARG);                                                                /* shut down: refused, no crash */

    /* a keyboard has no absolute axes; a tablet with a degenerate range is not trusted as absolute */
    f->name = "QEMU Virtio Keyboard"; f->has_abs = 0; f->npend = f->delivered = 0;
    assert(caldera_vinput_init(&d, &OPS, f, &pmm) == VINPUT_OK && !d.has_abs && strcmp(d.name, "QEMU Virtio Keyboard") == 0);
    caldera_vinput_shutdown(&d);
    f->has_abs = 1; f->absmax[0] = 0; assert(caldera_vinput_init(&d, &OPS, f, &pmm) == VINPUT_OK && !d.has_abs); caldera_vinput_shutdown(&d);
    assert(caldera_pmm_free_count(&pmm) == free0);
    printf("virtio-input driver test passed\n");
    free(f); free(mem);
    return 0;
}
