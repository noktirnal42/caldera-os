#include "virtio.h"

#if defined(__aarch64__)
#define WMB() __asm__ volatile("dmb ishst" ::: "memory")
#define RMB() __asm__ volatile("dmb ishld" ::: "memory")
#define MB() __asm__ volatile("dsb sy" ::: "memory")
#else
#define WMB() __sync_synchronize()
#define RMB() __sync_synchronize()
#define MB() __sync_synchronize()
#endif

static UINT32 rd(const caldera_virtio_dev *d, UINT32 reg) { return d->ops->read(d->ctx, reg); }
static void wr(const caldera_virtio_dev *d, UINT32 reg, UINT32 v) { d->ops->write(d->ctx, reg, v); }

/* Split ring layout (virtio 1.x): descriptor 16 bytes {addr, len, flags, next}; available ring {flags, idx, ring[]};
 * used ring {flags, idx, {id, len}[]}. */
static volatile UINT64 *desc_addr(const caldera_virtq *q, UINT32 i) { return (volatile UINT64 *)(q->desc + 16u * i); }
static volatile UINT32 *desc_len(const caldera_virtq *q, UINT32 i) { return (volatile UINT32 *)(q->desc + 16u * i + 8); }
static volatile UINT16 *desc_flags(const caldera_virtq *q, UINT32 i) { return (volatile UINT16 *)(q->desc + 16u * i + 12); }
static volatile UINT16 *desc_next(const caldera_virtq *q, UINT32 i) { return (volatile UINT16 *)(q->desc + 16u * i + 14); }
static volatile UINT16 *avail_idx(const caldera_virtq *q) { return (volatile UINT16 *)(q->avail + 2); }
static volatile UINT16 *avail_ring(const caldera_virtq *q, UINT32 i) { return (volatile UINT16 *)(q->avail + 4 + 2u * i); }
static volatile UINT16 *used_idx(const caldera_virtq *q) { return (volatile UINT16 *)(q->used + 2); }
static volatile UINT32 *used_id(const caldera_virtq *q, UINT32 i) { return (volatile UINT32 *)(q->used + 4 + 8u * i); }
static volatile UINT32 *used_len(const caldera_virtq *q, UINT32 i) { return (volatile UINT32 *)(q->used + 8 + 8u * i); }

int caldera_virtio_probe(const caldera_virtio_ops *ops, void *ctx, UINT32 *device_id, UINT32 *vendor_id) {
    if (!ops || !ops->read || !ops->write) return 0;
    if (ops->read(ctx, VIRTIO_REG_MAGIC) != VIRTIO_MMIO_MAGIC) return 0;
    UINT32 version = ops->read(ctx, VIRTIO_REG_VERSION), id = ops->read(ctx, VIRTIO_REG_DEVICE_ID);
    if (id == 0) return 0;                       /* an empty transport slot */
    if (version != 2) return -1;                 /* legacy (v1) layout is not supported */
    if (device_id) *device_id = id;
    if (vendor_id) *vendor_id = ops->read(ctx, VIRTIO_REG_VENDOR_ID);
    return 1;
}

void caldera_virtio_reset(caldera_virtio_dev *dev) {
    if (!dev || !dev->ops) return;
    wr(dev, VIRTIO_REG_STATUS, 0);
    MB();
    for (UINT32 i = 0; i < 1000 && rd(dev, VIRTIO_REG_STATUS) != 0; ++i) { } /* reset completes when status reads zero */
}

UINT32 caldera_virtio_status(caldera_virtio_dev *dev) { return dev && dev->ops ? rd(dev, VIRTIO_REG_STATUS) : 0xFFFFFFFFu; }

UINT32 caldera_virtio_ack_interrupt(caldera_virtio_dev *dev) {
    if (!dev || !dev->ops) return 0;
    UINT32 status = rd(dev, VIRTIO_REG_INTERRUPT_STATUS);
    if (status) wr(dev, VIRTIO_REG_INTERRUPT_ACK, status);
    return status;
}

static UINT64 device_features(caldera_virtio_dev *dev) {
    wr(dev, VIRTIO_REG_DEVICE_FEATURES_SEL, 0);
    UINT64 low = rd(dev, VIRTIO_REG_DEVICE_FEATURES);
    wr(dev, VIRTIO_REG_DEVICE_FEATURES_SEL, 1);
    UINT64 high = rd(dev, VIRTIO_REG_DEVICE_FEATURES);
    return low | high << 32;
}

int caldera_virtio_begin(caldera_virtio_dev *dev, const caldera_virtio_ops *ops, void *ctx, UINT64 wanted) {
    if (!dev || !ops) return 0;
    UINT32 id, vendor;
    dev->ops = ops; dev->ctx = ctx; dev->features = 0;
    if (caldera_virtio_probe(ops, ctx, &id, &vendor) != 1) return 0;
    dev->device_id = id; dev->vendor_id = vendor;
    caldera_virtio_reset(dev);
    wr(dev, VIRTIO_REG_STATUS, VIRTIO_STATUS_ACK);
    wr(dev, VIRTIO_REG_STATUS, VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER);
    UINT64 offered = device_features(dev);
    if (!(offered & VIRTIO_F_VERSION_1)) goto fail;                 /* only modern devices */
    UINT64 accepted = VIRTIO_F_VERSION_1 | (wanted & offered);
    wr(dev, VIRTIO_REG_DRIVER_FEATURES_SEL, 0);
    wr(dev, VIRTIO_REG_DRIVER_FEATURES, (UINT32)accepted);
    wr(dev, VIRTIO_REG_DRIVER_FEATURES_SEL, 1);
    wr(dev, VIRTIO_REG_DRIVER_FEATURES, (UINT32)(accepted >> 32));
    wr(dev, VIRTIO_REG_STATUS, VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK);
    if (!(rd(dev, VIRTIO_REG_STATUS) & VIRTIO_STATUS_FEATURES_OK)) goto fail; /* the device rejected our feature set */
    dev->features = accepted;
    return 1;
fail:
    wr(dev, VIRTIO_REG_STATUS, VIRTIO_STATUS_FAILED);
    return 0;
}

int caldera_virtio_driver_ok(caldera_virtio_dev *dev) {
    if (!dev || !dev->ops) return 0;
    wr(dev, VIRTIO_REG_STATUS, VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK | VIRTIO_STATUS_DRIVER_OK);
    UINT32 s = rd(dev, VIRTIO_REG_STATUS);
    if (s & (VIRTIO_STATUS_NEEDS_RESET | VIRTIO_STATUS_FAILED)) return 0;
    return 1;
}

int caldera_virtq_init(caldera_virtq *q, caldera_virtio_dev *dev, UINT32 index, UINT16 want_size, caldera_pmm *pmm) {
    if (!q || !dev || !pmm || want_size == 0) return 0;
    UINT8 *z = (UINT8 *)q;
    for (UINT64 i = 0; i < sizeof *q; ++i) z[i] = 0;
    wr(dev, VIRTIO_REG_QUEUE_SEL, index);
    if (rd(dev, VIRTIO_REG_QUEUE_READY)) return 0;               /* already in use */
    UINT32 max = rd(dev, VIRTIO_REG_QUEUE_NUM_MAX);
    if (max == 0) return 0;                                       /* queue does not exist */
    UINT32 size = want_size < max ? want_size : max;
    while (size & (size - 1)) size &= size - 1;                   /* power of two */
    if (size > 256) size = 256;                                   /* three rings must fit the pages below */
    UINT64 desc_bytes = 16ull * size, avail_bytes = 6ull + 2ull * size, used_bytes = 6ull + 8ull * size;
    UINT64 avail_off = desc_bytes, used_off = (avail_off + avail_bytes + 3) & ~3ull;
    UINT64 total = used_off + used_bytes;
    UINT64 pages = (total + CALDERA_PAGE_SIZE - 1) / CALDERA_PAGE_SIZE;
    UINT64 mem = caldera_pmm_alloc_contiguous(pmm, pages);        /* zeroed */
    if (!mem) return 0;
    q->dev = dev; q->index = index; q->size = (UINT16)size; q->memory = mem; q->pages = pages; q->pmm = pmm;
    q->desc = (volatile UINT8 *)(UINTN)mem;
    q->avail = (volatile UINT8 *)(UINTN)(mem + avail_off);
    q->used = (volatile UINT8 *)(UINTN)(mem + used_off);
    for (UINT32 i = 0; i < size; ++i) *desc_next(q, i) = (UINT16)(i + 1); /* chain every descriptor into the free list */
    q->free_head = 0; q->free_count = (UINT16)size; q->last_used = 0;
    wr(dev, VIRTIO_REG_QUEUE_NUM, size);
    wr(dev, VIRTIO_REG_QUEUE_DESC_LOW, (UINT32)mem);                wr(dev, VIRTIO_REG_QUEUE_DESC_HIGH, (UINT32)(mem >> 32));
    wr(dev, VIRTIO_REG_QUEUE_DRIVER_LOW, (UINT32)(mem + avail_off)); wr(dev, VIRTIO_REG_QUEUE_DRIVER_HIGH, (UINT32)((mem + avail_off) >> 32));
    wr(dev, VIRTIO_REG_QUEUE_DEVICE_LOW, (UINT32)(mem + used_off));  wr(dev, VIRTIO_REG_QUEUE_DEVICE_HIGH, (UINT32)((mem + used_off) >> 32));
    MB();
    wr(dev, VIRTIO_REG_QUEUE_READY, 1);
    return 1;
}

void caldera_virtq_destroy(caldera_virtq *q) {
    if (!q || !q->dev || !q->pmm) return;
    wr(q->dev, VIRTIO_REG_QUEUE_SEL, q->index);
    wr(q->dev, VIRTIO_REG_QUEUE_READY, 0);
    caldera_pmm_free_range(q->pmm, q->memory, q->pages);
    q->pmm = 0; q->dev = 0;
}

int caldera_virtq_add(caldera_virtq *q, const caldera_virtq_seg *segs, UINT32 count) {
    if (!q || !q->dev || !segs || count == 0 || count > q->free_count) return -1;
    for (UINT32 i = 0; i < count; ++i) if (segs[i].len == 0) return -1;
    UINT16 head = q->free_head, cur = head;
    for (UINT32 i = 0; i < count; ++i) {
        UINT16 next = *desc_next(q, cur);
        *desc_addr(q, cur) = segs[i].addr;
        *desc_len(q, cur) = segs[i].len;
        *desc_flags(q, cur) = (UINT16)((segs[i].device_writes ? VIRTIO_DESC_F_WRITE : 0) | (i + 1 < count ? VIRTIO_DESC_F_NEXT : 0));
        if (i + 1 < count) *desc_next(q, cur) = next;
        else q->free_head = next;
        cur = next;
    }
    q->free_count = (UINT16)(q->free_count - count);
    UINT16 slot = *avail_idx(q);
    *avail_ring(q, slot % q->size) = head;
    WMB();                                          /* the ring entry and descriptors before the index that publishes them */
    *avail_idx(q) = (UINT16)(slot + 1);
    return head;
}

void caldera_virtq_kick(caldera_virtq *q) {
    if (!q || !q->dev) return;
    MB();
    wr(q->dev, VIRTIO_REG_QUEUE_NOTIFY, q->index);
}

int caldera_virtq_poll(caldera_virtq *q, UINT32 *head, UINT32 *written) {
    if (!q || !q->dev) return 0;
    if (*used_idx(q) == q->last_used) return 0;
    RMB();                                          /* the index before the entry it announces */
    UINT32 slot = q->last_used % q->size;
    UINT32 id = *used_id(q, slot), len = *used_len(q, slot);
    if (id >= q->size) return 0;                    /* a misbehaving device: ignore it rather than corrupt the free list */
    UINT32 freed = 1, cur = id;
    while ((*desc_flags(q, cur) & VIRTIO_DESC_F_NEXT) && freed < q->size) { cur = *desc_next(q, cur); ++freed; }
    *desc_next(q, cur) = q->free_head;             /* the whole chain returns to the free list */
    q->free_head = (UINT16)id;
    q->free_count = (UINT16)(q->free_count + freed);
    ++q->last_used;
    if (head) *head = id;
    if (written) *written = len;
    return 1;
}
