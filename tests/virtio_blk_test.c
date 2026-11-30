#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/arch/aarch64/virtio_blk.h"

/* A software virtio-mmio block device: processes the driver's queue when notified and records any protocol violation. */
typedef struct {
    UINT32 magic, version, device_id;
    UINT64 features, drv_features;
    UINT32 status, dev_sel, drv_sel, qsel, config_gen_reads;
    UINT32 qmax, qnum, qready;
    UINT64 desc, avail, used;
    UINT16 last_avail;
    UINT8 *disk; UINT64 capacity;
    int hang, reject_features, flip_generation;
    long ioerr_sector;
    UINT64 requests, notifies, protocol_errors, last_chain_len;
    UINT32 last_type;
} fake_t;

static UINT32 f_read(void *c, UINT32 off) {
    fake_t *f = c;
    switch (off) {
    case VIRTIO_REG_MAGIC: return f->magic;
    case VIRTIO_REG_VERSION: return f->version;
    case VIRTIO_REG_DEVICE_ID: return f->device_id;
    case VIRTIO_REG_VENDOR_ID: return 0x554d4551;
    case VIRTIO_REG_DEVICE_FEATURES: return (UINT32)(f->dev_sel ? f->features >> 32 : f->features);
    case VIRTIO_REG_QUEUE_NUM_MAX: return f->qsel == 0 ? f->qmax : 0;
    case VIRTIO_REG_QUEUE_READY: return f->qready;
    case VIRTIO_REG_STATUS: return f->status;
    case VIRTIO_REG_CONFIG_GENERATION: return f->flip_generation && f->config_gen_reads++ == 0 ? 0 : (f->flip_generation ? 1 : 0);
    case VIRTIO_REG_CONFIG: return (UINT32)f->capacity;
    case VIRTIO_REG_CONFIG + 4: return (UINT32)(f->capacity >> 32);
    default: return 0;
    }
}

static void process(fake_t *f) {
    volatile UINT16 *aidx = (volatile UINT16 *)(UINTN)(f->avail + 2);
    while (!f->hang && f->last_avail != *aidx) {            /* a hung device leaves requests queued, to finish later */
        UINT16 head = *(volatile UINT16 *)(UINTN)(f->avail + 4 + 2u * (f->last_avail % f->qnum));
        ++f->last_avail;
        UINT64 d_addr[4]; UINT32 d_len[4], d_flags[4], n = 0, cur = head;
        for (;;) {
            UINT8 *d = (UINT8 *)(UINTN)(f->desc + 16u * cur);
            if (n >= 4) { ++f->protocol_errors; break; }
            memcpy(&d_addr[n], d, 8); memcpy(&d_len[n], d + 8, 4);
            UINT16 fl, nx; memcpy(&fl, d + 12, 2); memcpy(&nx, d + 14, 2);
            d_flags[n++] = fl;
            if (!(fl & VIRTIO_DESC_F_NEXT)) break;
            cur = nx;
        }
        f->last_chain_len = n;
        UINT32 written = 0;
        if (n < 2 || n > 3 || d_len[0] != 16 || (d_flags[0] & VIRTIO_DESC_F_WRITE) || d_len[n - 1] != 1 || !(d_flags[n - 1] & VIRTIO_DESC_F_WRITE)) {
            ++f->protocol_errors;
        } else if (!f->hang) {
            UINT32 hdr[4]; memcpy(hdr, (void *)(UINTN)d_addr[0], 16);
            UINT32 type = hdr[0]; UINT64 sector = hdr[2] | (UINT64)hdr[3] << 32;
            f->last_type = type; ++f->requests;
            UINT8 *status = (UINT8 *)(UINTN)d_addr[n - 1];
            if (hdr[1] != 0) ++f->protocol_errors;
            if (type == 4) {
                if (n != 2) ++f->protocol_errors;
                *status = 0;
            } else if (type == 0 || type == 1) {
                if (n != 3) { ++f->protocol_errors; continue; }
                int dev_writes = (d_flags[1] & VIRTIO_DESC_F_WRITE) != 0;
                if (dev_writes != (type == 0)) ++f->protocol_errors;      /* direction flag must match the operation */
                UINT64 sectors = d_len[1] / 512;
                if (d_len[1] % 512 || sector + sectors > f->capacity || (f->ioerr_sector >= 0 && (UINT64)f->ioerr_sector >= sector && (UINT64)f->ioerr_sector < sector + sectors)) {
                    *status = 1;                                           /* IOERR */
                } else {
                    if (type == 0) { memcpy((void *)(UINTN)d_addr[1], f->disk + sector * 512, d_len[1]); written = d_len[1]; }
                    else memcpy(f->disk + sector * 512, (void *)(UINTN)d_addr[1], d_len[1]);
                    *status = 0;
                }
            } else *status = 2;                                            /* UNSUPP */
            written += 1;
        } else continue;                                                   /* hung: never completes */
        volatile UINT16 *uidx = (volatile UINT16 *)(UINTN)(f->used + 2);
        UINT16 u = *uidx;
        UINT8 *entry = (UINT8 *)(UINTN)(f->used + 4 + 8u * (u % f->qnum));
        UINT32 id = head; memcpy(entry, &id, 4); memcpy(entry + 4, &written, 4);
        __sync_synchronize();
        *uidx = (UINT16)(u + 1);
    }
}

static void f_write(void *c, UINT32 off, UINT32 v) {
    fake_t *f = c;
    switch (off) {
    case VIRTIO_REG_DEVICE_FEATURES_SEL: f->dev_sel = v; break;
    case VIRTIO_REG_DRIVER_FEATURES_SEL: f->drv_sel = v; break;
    case VIRTIO_REG_DRIVER_FEATURES: if (f->drv_sel) f->drv_features = (f->drv_features & 0xFFFFFFFFull) | (UINT64)v << 32; else f->drv_features = (f->drv_features & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_SEL: f->qsel = v; break;
    case VIRTIO_REG_QUEUE_NUM: if (v > f->qmax || (v & (v - 1))) ++f->protocol_errors; f->qnum = v; break;
    case VIRTIO_REG_QUEUE_READY: f->qready = v; break;
    case VIRTIO_REG_QUEUE_DESC_LOW: f->desc = (f->desc & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_DESC_HIGH: f->desc = (f->desc & 0xFFFFFFFFull) | (UINT64)v << 32; break;
    case VIRTIO_REG_QUEUE_DRIVER_LOW: f->avail = (f->avail & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_DRIVER_HIGH: f->avail = (f->avail & 0xFFFFFFFFull) | (UINT64)v << 32; break;
    case VIRTIO_REG_QUEUE_DEVICE_LOW: f->used = (f->used & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_DEVICE_HIGH: f->used = (f->used & 0xFFFFFFFFull) | (UINT64)v << 32; break;
    case VIRTIO_REG_STATUS:
        if (v == 0) { f->status = 0; f->qready = 0; f->last_avail = 0; break; }
        if ((v & VIRTIO_STATUS_FEATURES_OK) && (f->reject_features || !(f->drv_features & VIRTIO_F_VERSION_1) || (f->drv_features & ~f->features))) v &= ~VIRTIO_STATUS_FEATURES_OK;
        f->status = v;
        break;
    case VIRTIO_REG_QUEUE_NOTIFY: ++f->notifies; if (f->qready && f->qsel == 0) process(f); break;
    default: break;
    }
}
static const caldera_virtio_ops OPS = { f_read, f_write };

#define PAGES 400ULL
static char *mem;
static caldera_pmm pmm;
static UINT8 *disk;
#define DISK_SECTORS 1000ULL

static void pat(UINT8 *p, UINT64 sector, UINT32 nsectors) {
    for (UINT64 k = 0; k < nsectors; ++k) for (UINT64 j = 0; j < 512; ++j) p[k * 512 + j] = (UINT8)(((sector + k) * 131 + j * 7 + (j >> 5)) ^ 0x5A);   /* depends only on the absolute sector */
}
static fake_t make_fake(UINT64 features) {
    fake_t f; memset(&f, 0, sizeof f);
    f.magic = VIRTIO_MMIO_MAGIC; f.version = 2; f.device_id = VIRTIO_ID_BLOCK; f.qmax = 8;
    f.features = VIRTIO_F_VERSION_1 | features; f.disk = disk; f.capacity = DISK_SECTORS; f.ioerr_sector = -1;
    for (UINT64 s = 0; s < DISK_SECTORS; ++s) pat(disk + s * 512, s, 1);
    return f;
}

static void test_probe(void) {
    fake_t f = make_fake(0);
    UINT32 id = 0, vendor = 0;
    assert(caldera_virtio_probe(&OPS, &f, &id, &vendor) == 1 && id == VIRTIO_ID_BLOCK && vendor == 0x554d4551);
    f.magic = 0; assert(caldera_virtio_probe(&OPS, &f, &id, 0) == 0);
    f.magic = VIRTIO_MMIO_MAGIC; f.device_id = 0; assert(caldera_virtio_probe(&OPS, &f, &id, 0) == 0);     /* empty slot */
    f.device_id = 2; f.version = 1; assert(caldera_virtio_probe(&OPS, &f, &id, 0) == -1);                   /* legacy */
    f.version = 3; assert(caldera_virtio_probe(&OPS, &f, &id, 0) == -1);
    assert(caldera_virtio_probe(0, &f, &id, 0) == 0);
}

static void test_init_failures(void) {
    UINT64 free0 = caldera_pmm_free_count(&pmm);
    caldera_vblk vb;
    fake_t f = make_fake(0);
    f.features = 0;                                           /* no VERSION_1: a legacy-only device */
    assert(caldera_vblk_init(&vb, &OPS, &f, &pmm) == VBLK_E_DEVICE && (f.status & VIRTIO_STATUS_FAILED));
    f = make_fake(0); f.reject_features = 1;                  /* device refuses FEATURES_OK */
    assert(caldera_vblk_init(&vb, &OPS, &f, &pmm) == VBLK_E_DEVICE && (f.status & VIRTIO_STATUS_FAILED));
    f = make_fake(0); f.device_id = VIRTIO_ID_NET;            /* wrong kind of device */
    assert(caldera_vblk_init(&vb, &OPS, &f, &pmm) == VBLK_E_DEVICE && f.status == 0);
    f = make_fake(0); f.qmax = 0;                             /* no queue 0 */
    assert(caldera_vblk_init(&vb, &OPS, &f, &pmm) == VBLK_E_DEVICE);
    f = make_fake(0); f.version = 1;
    assert(caldera_vblk_init(&vb, &OPS, &f, &pmm) == VBLK_E_DEVICE);
    assert(caldera_vblk_init(0, &OPS, &f, &pmm) == VBLK_E_ARG && caldera_vblk_init(&vb, 0, &f, &pmm) == VBLK_E_ARG && caldera_vblk_init(&vb, &OPS, &f, 0) == VBLK_E_ARG);
    assert(caldera_pmm_free_count(&pmm) == free0);            /* every failure path released its DMA memory */
}

static void test_basic(void) {
    UINT64 free0 = caldera_pmm_free_count(&pmm);
    caldera_vblk vb;
    fake_t f = make_fake(VIRTIO_BLK_F_FLUSH | VIRTIO_BLK_F_RO * 0);
    f.flip_generation = 1;                                     /* capacity read must be retried once */
    assert(caldera_vblk_init(&vb, &OPS, &f, &pmm) == VBLK_OK);
    assert(vb.capacity == DISK_SECTORS && !vb.read_only && vb.can_flush && (f.status & VIRTIO_STATUS_DRIVER_OK) && vb.queue.size == 8);
    assert(f.config_gen_reads >= 3);
    assert(f.drv_features == (VIRTIO_F_VERSION_1 | VIRTIO_BLK_F_FLUSH));   /* only what we asked for and the device offered */

    UINT8 buf[512 * 300], want[512 * 300];
    assert(caldera_vblk_read(&vb, 5, 3, buf) == VBLK_OK); pat(want, 5, 3); assert(!memcmp(buf, want, 512 * 3));
    assert(caldera_vblk_read(&vb, 999, 1, buf) == VBLK_OK); pat(want, 999, 1); assert(!memcmp(buf, want, 512));   /* last sector */
    /* 300 sectors: three requests (128 + 128 + 44) */
    UINT64 before = f.requests;
    assert(caldera_vblk_read(&vb, 100, 300, buf) == VBLK_OK && f.requests - before == 3);
    pat(want, 100, 300); assert(!memcmp(buf, want, 512 * 300));
    /* write, read back, neighbours untouched, flush */
    UINT8 w[512 * 4]; for (int i = 0; i < 512 * 4; ++i) w[i] = (UINT8)(i * 11 + 3);
    assert(caldera_vblk_write(&vb, 200, 4, w) == VBLK_OK);
    assert(!memcmp(disk + 200 * 512, w, sizeof w));
    pat(want, 199, 1); assert(!memcmp(disk + 199 * 512, want, 512));
    pat(want, 204, 1); assert(!memcmp(disk + 204 * 512, want, 512));
    assert(caldera_vblk_flush(&vb) == VBLK_OK && f.last_type == 4);
    /* argument and range checks: nothing is sent */
    UINT64 sent = f.requests;
    assert(caldera_vblk_read(&vb, 1000, 1, buf) == VBLK_E_RANGE && caldera_vblk_read(&vb, 999, 2, buf) == VBLK_E_RANGE);
    assert(caldera_vblk_read(&vb, ~0ULL, 1, buf) == VBLK_E_RANGE && caldera_vblk_read(&vb, 0, ~0U, buf) == VBLK_E_RANGE);
    assert(caldera_vblk_read(&vb, 0, 0, buf) == VBLK_E_ARG && caldera_vblk_read(&vb, 0, 1, 0) == VBLK_E_ARG);
    assert(caldera_vblk_read(0, 0, 1, buf) == VBLK_E_ARG);
    assert(caldera_vblk_raw(&vb, 0, 0, buf, 100) == VBLK_E_ARG && caldera_vblk_raw(&vb, 9, 0, buf, 512) == VBLK_E_ARG && caldera_vblk_raw(&vb, 4, 0, buf, 512) == VBLK_E_ARG);
    vb.busy = 1; assert(caldera_vblk_read(&vb, 0, 1, buf) == VBLK_E_BUSY); vb.busy = 0;
    assert(f.requests == sent && f.protocol_errors == 0);

    caldera_vblk_shutdown(&vb);
    assert(f.status == 0 && f.qready == 0 && caldera_pmm_free_count(&pmm) == free0);
    assert(caldera_vblk_read(&vb, 0, 1, buf) != VBLK_OK);       /* unusable after shutdown */
    caldera_vblk_shutdown(&vb);                                  /* idempotent */
    assert(caldera_pmm_free_count(&pmm) == free0);
}

static void test_read_only_and_flush(void) {
    caldera_vblk vb;
    fake_t f = make_fake(VIRTIO_BLK_F_RO);
    assert(caldera_vblk_init(&vb, &OPS, &f, &pmm) == VBLK_OK && vb.read_only && !vb.can_flush);
    UINT8 b[512] = {0};
    assert(caldera_vblk_write(&vb, 0, 1, b) == VBLK_E_RO && caldera_vblk_raw(&vb, 1, 0, b, 512) == VBLK_E_RO && f.requests == 0);
    assert(caldera_vblk_flush(&vb) == VBLK_OK && f.requests == 0);                   /* read-only: nothing to flush */
    assert(caldera_vblk_read(&vb, 0, 1, b) == VBLK_OK);
    caldera_vblk_shutdown(&vb);
    fake_t g = make_fake(0);                                                          /* no flush feature offered */
    assert(caldera_vblk_init(&vb, &OPS, &g, &pmm) == VBLK_OK && !vb.can_flush);
    assert(caldera_vblk_flush(&vb) == VBLK_E_UNSUPPORTED && g.requests == 0);
    caldera_vblk_shutdown(&vb);
}

static void test_errors_and_hang(void) {
    UINT64 free0 = caldera_pmm_free_count(&pmm);
    caldera_vblk vb;
    fake_t f = make_fake(0);
    assert(caldera_vblk_init(&vb, &OPS, &f, &pmm) == VBLK_OK);
    UINT8 buf[512 * 8];
    f.ioerr_sector = 20;                                                              /* the device reports an I/O error */
    assert(caldera_vblk_read(&vb, 18, 4, buf) == VBLK_E_IO && vb.errors == 1);
    assert(caldera_vblk_read(&vb, 30, 1, buf) == VBLK_OK && !vb.broken);              /* one bad request does not poison the driver */
    assert(vb.queue.free_count == vb.queue.size);
    assert(caldera_vblk_raw(&vb, 0, 5000, buf, 512) == VBLK_E_IO);                    /* beyond the end, bypassing the check */
    f.ioerr_sector = -1;
    /* a hung device: bounded wait, then the driver refuses to reuse buffers the device may still own */
    vb.spin_limit = 1000; f.hang = 1;
    assert(caldera_vblk_read(&vb, 0, 1, buf) == VBLK_E_TIMEOUT && vb.broken);
    f.hang = 0;
    assert(caldera_vblk_read(&vb, 0, 1, buf) == VBLK_E_DEVICE);
    assert(caldera_vblk_flush(&vb) == VBLK_E_DEVICE);
    caldera_vblk_shutdown(&vb);
    assert(caldera_pmm_free_count(&pmm) == free0);
}

static fake_t *waiting_fake; static UINT64 wait_calls, complete_on_call;
static int waiter(void *ctx, UINT64 attempt) {
    (void)ctx; ++wait_calls;
    assert(attempt == wait_calls && caldera_irqs_masked());          /* contract: called with IRQs masked */
    if (complete_on_call && wait_calls == complete_on_call) { waiting_fake->hang = 0; process(waiting_fake); }   /* the "interrupt" */
    return complete_on_call != 0 || wait_calls < 3;                  /* 0 = give up */
}

static void test_wait_hook(void) {
    caldera_vblk vb;
    fake_t f = make_fake(0);
    assert(caldera_vblk_init(&vb, &OPS, &f, &pmm) == VBLK_OK);
    UINT8 buf[512], want[512];
    waiting_fake = &f; vb.wait = waiter;
    /* the device finishes only after the driver has waited three times: no spinning, correct data */
    f.hang = 1; wait_calls = 0; complete_on_call = 3;
    vb.spin_limit = 1;                                               /* proves the hook, not the spin limit, governs waiting */
    assert(caldera_vblk_read(&vb, 42, 1, buf) == VBLK_OK && wait_calls == 3 && vb.waits == 3);
    pat(want, 42, 1); assert(!memcmp(buf, want, 512));
    /* a completion already there: the hook is never called */
    f.hang = 0; wait_calls = 0;
    assert(caldera_vblk_read(&vb, 43, 1, buf) == VBLK_OK && wait_calls == 0);
    /* the hook gives up: timeout, and the driver is marked broken */
    f.hang = 1; wait_calls = 0; complete_on_call = 0;
    assert(caldera_vblk_read(&vb, 44, 1, buf) == VBLK_E_TIMEOUT && wait_calls == 3 && vb.broken);
    assert(!caldera_irqs_masked());                                  /* IRQ state restored on every path */
    f.hang = 0;
    caldera_vblk_shutdown(&vb);
}

static void test_wraparound(void) {
    caldera_vblk vb;
    fake_t f = make_fake(0);
    assert(caldera_vblk_init(&vb, &OPS, &f, &pmm) == VBLK_OK);
    UINT8 buf[512], want[512];
    for (UINT32 i = 0; i < 70000; ++i) {                                              /* the 16-bit ring indices wrap past 65535 */
        UINT64 s = i % DISK_SECTORS;
        assert(caldera_vblk_read(&vb, s, 1, buf) == VBLK_OK);
        if (i % 997 == 0) { pat(want, s, 1); assert(!memcmp(buf, want, 512)); }
    }
    assert(vb.queue.last_used == (UINT16)70000 && vb.queue.free_count == vb.queue.size && f.protocol_errors == 0 && f.requests == 70000);
    caldera_vblk_shutdown(&vb);
}

static void test_queue_layer(void) {
    UINT64 free0 = caldera_pmm_free_count(&pmm);
    fake_t f = make_fake(0);
    caldera_virtio_dev dev; caldera_virtq q;
    assert(caldera_virtio_begin(&dev, &OPS, &f, 0));
    /* size rounding: the device's maximum and powers of two */
    f.qmax = 6; assert(caldera_virtq_init(&q, &dev, 0, 8, &pmm) && q.size == 4); caldera_virtq_destroy(&q);
    f.qmax = 1024; f.qready = 0; assert(caldera_virtq_init(&q, &dev, 0, 100, &pmm) && q.size == 64); caldera_virtq_destroy(&q);
    f.qmax = 1024; f.qready = 0; assert(caldera_virtq_init(&q, &dev, 0, 1000, &pmm) && q.size == 256); caldera_virtq_destroy(&q);
    f.qmax = 8; f.qready = 0; assert(!caldera_virtq_init(&q, &dev, 0, 0, &pmm) && !caldera_virtq_init(&q, &dev, 1, 8, &pmm));   /* queue 1 missing */
    assert(caldera_virtq_init(&q, &dev, 0, 8, &pmm) && q.size == 8);
    { caldera_virtq again; UINT64 before = caldera_pmm_free_count(&pmm); assert(!caldera_virtq_init(&again, &dev, 0, 8, &pmm) && caldera_pmm_free_count(&pmm) == before); } /* a live queue is refused, nothing allocated */

    /* descriptors: chains that fit, a chain that does not, out-of-order completion, recycling */
    UINT8 b[16];
    caldera_virtq_seg s3[3] = {{(UINT64)(UINTN)b, 16, 0}, {(UINT64)(UINTN)b, 16, 1}, {(UINT64)(UINTN)b, 1, 1}};
    int h1 = caldera_virtq_add(&q, s3, 3), h2 = caldera_virtq_add(&q, s3, 3);
    assert(h1 >= 0 && h2 >= 0 && h1 != h2 && q.free_count == 2);
    assert(caldera_virtq_add(&q, s3, 3) == -1 && q.free_count == 2);                  /* does not fit: nothing consumed */
    caldera_virtq_seg zero[1] = {{(UINT64)(UINTN)b, 0, 0}};
    assert(caldera_virtq_add(&q, zero, 1) == -1 && caldera_virtq_add(&q, s3, 0) == -1 && caldera_virtq_add(&q, 0, 1) == -1);
    int h3 = caldera_virtq_add(&q, s3, 2); assert(h3 >= 0 && q.free_count == 0);
    assert(caldera_virtq_add(&q, s3, 1) == -1);
    UINT32 head, len;
    assert(!caldera_virtq_poll(&q, &head, &len));                                     /* nothing completed yet */
    /* complete them out of order, as a device may */
    volatile UINT16 *uidx = (volatile UINT16 *)(UINTN)(q.used + 2);
    UINT32 order[3] = {(UINT32)h2, (UINT32)h3, (UINT32)h1};
    for (int i = 0; i < 3; ++i) { UINT32 *e = (UINT32 *)(UINTN)(q.used + 4 + 8u * i); e[0] = order[i]; e[1] = 100 + i; }
    *uidx = 3;
    for (int i = 0; i < 3; ++i) { assert(caldera_virtq_poll(&q, &head, &len) && head == order[i] && len == (UINT32)(100 + i)); }
    assert(q.free_count == 8 && !caldera_virtq_poll(&q, &head, &len));
    /* a device returning a nonsense id must not corrupt the free list */
    { UINT32 *e = (UINT32 *)(UINTN)(q.used + 4 + 8u * 3); e[0] = 999; e[1] = 0; *uidx = 4; }
    assert(!caldera_virtq_poll(&q, &head, &len) && q.free_count == 8);
    caldera_virtq_destroy(&q);
    caldera_virtq_destroy(&q);                                                        /* idempotent */
    caldera_virtio_reset(&dev);
    assert(caldera_pmm_free_count(&pmm) == free0);
}

int main(void) {
    mem = aligned_alloc(4096, PAGES * 4096);
    disk = malloc(DISK_SECTORS * 512);
    assert(mem && disk);
    UINT64 base = (UINT64)(UINTN)mem;
    assert(caldera_pmm_init(&pmm, base, base + PAGES * 4096));
    test_probe();
    test_init_failures();
    test_basic();
    test_read_only_and_flush();
    test_errors_and_hang();
    test_wait_hook();
    test_wraparound();
    test_queue_layer();
    free(mem); free(disk);
    puts("virtio transport, virtqueue and block driver tests passed");
    return 0;
}
