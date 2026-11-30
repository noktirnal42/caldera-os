#ifndef CALDERA_ARM64_VIRTIO_H
#define CALDERA_ARM64_VIRTIO_H
#include "pmm.h"

/* virtio 1.x over MMIO (version 2 transport, "modern" devices only) with split virtqueues.
 * Register access goes through `caldera_virtio_ops`, so the same code drives real MMIO in the kernel and a
 * simulated device in host tests. No kernel state is used beyond the page allocator for DMA memory, which keeps
 * the driver movable to user space once MMIO, interrupt and DMA capabilities exist. Devices are polled
 * (no interrupts yet). DMA addresses are physical; RAM is identity-mapped, so a kernel pointer is its own
 * DMA address. Not preempt-safe by itself: callers serialise (virtio-blk enforces one request in flight). */
#define VIRTIO_MMIO_MAGIC 0x74726976u /* "virt" */
enum {
    VIRTIO_REG_MAGIC = 0x000, VIRTIO_REG_VERSION = 0x004, VIRTIO_REG_DEVICE_ID = 0x008, VIRTIO_REG_VENDOR_ID = 0x00c,
    VIRTIO_REG_DEVICE_FEATURES = 0x010, VIRTIO_REG_DEVICE_FEATURES_SEL = 0x014,
    VIRTIO_REG_DRIVER_FEATURES = 0x020, VIRTIO_REG_DRIVER_FEATURES_SEL = 0x024,
    VIRTIO_REG_QUEUE_SEL = 0x030, VIRTIO_REG_QUEUE_NUM_MAX = 0x034, VIRTIO_REG_QUEUE_NUM = 0x038, VIRTIO_REG_QUEUE_READY = 0x044,
    VIRTIO_REG_QUEUE_NOTIFY = 0x050, VIRTIO_REG_INTERRUPT_STATUS = 0x060, VIRTIO_REG_INTERRUPT_ACK = 0x064, VIRTIO_REG_STATUS = 0x070,
    VIRTIO_REG_QUEUE_DESC_LOW = 0x080, VIRTIO_REG_QUEUE_DESC_HIGH = 0x084,
    VIRTIO_REG_QUEUE_DRIVER_LOW = 0x090, VIRTIO_REG_QUEUE_DRIVER_HIGH = 0x094,
    VIRTIO_REG_QUEUE_DEVICE_LOW = 0x0a0, VIRTIO_REG_QUEUE_DEVICE_HIGH = 0x0a4,
    VIRTIO_REG_CONFIG_GENERATION = 0x0fc, VIRTIO_REG_CONFIG = 0x100
};
enum { VIRTIO_STATUS_ACK = 1, VIRTIO_STATUS_DRIVER = 2, VIRTIO_STATUS_DRIVER_OK = 4, VIRTIO_STATUS_FEATURES_OK = 8,
       VIRTIO_STATUS_NEEDS_RESET = 0x40, VIRTIO_STATUS_FAILED = 0x80 };
#define VIRTIO_F_VERSION_1 (1ULL << 32)
enum { VIRTIO_ID_NET = 1, VIRTIO_ID_BLOCK = 2, VIRTIO_ID_CONSOLE = 3, VIRTIO_ID_RNG = 4, VIRTIO_ID_GPU = 16, VIRTIO_ID_INPUT = 18, VIRTIO_ID_SOUND = 25 };
#define VIRTIO_DESC_F_NEXT 1
#define VIRTIO_DESC_F_WRITE 2     /* device writes this buffer */

typedef struct {
    UINT32 (*read)(void *ctx, UINT32 offset);
    void (*write)(void *ctx, UINT32 offset, UINT32 value);
} caldera_virtio_ops;

typedef struct {
    const caldera_virtio_ops *ops;
    void *ctx;
    UINT32 device_id, vendor_id;
    UINT64 features;            /* negotiated */
} caldera_virtio_dev;

typedef struct { UINT64 addr; UINT32 len; int device_writes; } caldera_virtq_seg;

typedef struct {
    caldera_virtio_dev *dev;
    UINT32 index;
    UINT16 size, free_head, free_count, last_used;
    volatile UINT8 *desc, *avail, *used;
    UINT64 memory;              /* DMA page(s) owning the three rings */
    UINT64 pages;
    caldera_pmm *pmm;
} caldera_virtq;

/* Look at a transport: returns 1 and fills id/vendor if a virtio-mmio device with the modern (v2) layout is
 * present; 0 if nothing is there; -1 if it is present but unsupported (legacy v1 or a bad magic with data). */
int caldera_virtio_probe(const caldera_virtio_ops *ops, void *ctx, UINT32 *device_id, UINT32 *vendor_id);
/* Reset, acknowledge, negotiate: VERSION_1 plus any of `wanted` the device offers. Queues are added next,
 * then caldera_virtio_driver_ok(). Returns 1 on success; on failure the device is marked FAILED. */
int caldera_virtio_begin(caldera_virtio_dev *dev, const caldera_virtio_ops *ops, void *ctx, UINT64 wanted);
int caldera_virtio_driver_ok(caldera_virtio_dev *dev);
void caldera_virtio_reset(caldera_virtio_dev *dev);
UINT32 caldera_virtio_status(caldera_virtio_dev *dev);
/* Read and acknowledge the device's interrupt status (bit 0: used buffers, bit 1: configuration change). Call from the
 * interrupt handler's `pre` phase so the line drops. */
UINT32 caldera_virtio_ack_interrupt(caldera_virtio_dev *dev);

/* Set up queue `index` with up to `want_size` entries (rounded down to a power of two, at most the device's max). */
int caldera_virtq_init(caldera_virtq *q, caldera_virtio_dev *dev, UINT32 index, UINT16 want_size, caldera_pmm *pmm);
void caldera_virtq_destroy(caldera_virtq *q);
/* Put one buffer chain on the available ring. Returns the head descriptor, or -1 if the chain does not fit. */
int caldera_virtq_add(caldera_virtq *q, const caldera_virtq_seg *segs, UINT32 count);
void caldera_virtq_kick(caldera_virtq *q);
/* Take one finished chain, returning its head and the byte count the device wrote. 0 if none is ready. */
int caldera_virtq_poll(caldera_virtq *q, UINT32 *head, UINT32 *written);
#endif
