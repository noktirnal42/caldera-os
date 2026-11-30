#ifndef CALDERA_ARM64_VIRTIO_BLK_H
#define CALDERA_ARM64_VIRTIO_BLK_H
#include "virtio.h"

/* virtio-blk: 512-byte sectors, one request in flight, completion by polling. */
#define CALDERA_SECTOR 512u
#define VIRTIO_BLK_F_RO (1ULL << 5)
#define VIRTIO_BLK_F_FLUSH (1ULL << 9)
#define CALDERA_VBLK_CHUNK_SECTORS 128u      /* 64 KiB per request */
enum { VBLK_OK = 0, VBLK_E_ARG = -1, VBLK_E_RANGE = -2, VBLK_E_RO = -3, VBLK_E_IO = -4, VBLK_E_BUSY = -5,
       VBLK_E_TIMEOUT = -6, VBLK_E_DEVICE = -7, VBLK_E_UNSUPPORTED = -8 };

typedef struct {
    caldera_virtio_dev dev;
    caldera_virtq queue;
    UINT64 capacity;            /* sectors */
    int read_only, can_flush;
    int broken;                 /* a request timed out: its buffers may still be in use by the device */
    volatile int busy;
    UINT64 dma;                 /* page holding the request header and status byte */
    caldera_pmm *pmm;
    UINT64 spin_limit;          /* polling iterations before a request is declared lost */
    /* Optional: called with IRQs masked, after finding no completion, to wait for the device (e.g. sleep until its
     * interrupt). Return 1 to look again, 0 to give up (timeout). Without it the driver spins up to spin_limit. */
    int (*wait)(void *ctx, UINT64 attempt);
    void *wait_ctx;
    UINT64 waits;               /* times the wait hook ran */
    UINT64 requests, errors;
} caldera_vblk;

int caldera_vblk_init(caldera_vblk *vb, const caldera_virtio_ops *ops, void *ctx, caldera_pmm *pmm);
void caldera_vblk_shutdown(caldera_vblk *vb);
/* Whole-sector transfers, split into 64 KiB requests. `buffer` must be ordinary kernel RAM. */
int caldera_vblk_read(caldera_vblk *vb, UINT64 sector, UINT32 count, void *buffer);
int caldera_vblk_write(caldera_vblk *vb, UINT64 sector, UINT32 count, const void *buffer);
int caldera_vblk_flush(caldera_vblk *vb);
/* One raw request without the capacity check (type 0 read, 1 write, 4 flush), for exercising device error paths. */
int caldera_vblk_raw(caldera_vblk *vb, UINT32 type, UINT64 sector, void *buffer, UINT32 bytes);
#endif
