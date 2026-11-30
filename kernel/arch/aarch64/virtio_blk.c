#include "virtio_blk.h"

#define REQ_IN 0u
#define REQ_OUT 1u
#define REQ_FLUSH 4u
#define STATUS_OK 0
#define STATUS_UNSUPP 2

static UINT32 rd(const caldera_vblk *vb, UINT32 reg) { return vb->dev.ops->read(vb->dev.ctx, reg); }

int caldera_vblk_init(caldera_vblk *vb, const caldera_virtio_ops *ops, void *ctx, caldera_pmm *pmm) {
    if (!vb || !ops || !pmm) return VBLK_E_ARG;
    UINT8 *z = (UINT8 *)vb;
    for (UINT64 i = 0; i < sizeof *vb; ++i) z[i] = 0;
    vb->pmm = pmm;
    vb->spin_limit = 50000000ull;
    if (!caldera_virtio_begin(&vb->dev, ops, ctx, VIRTIO_BLK_F_RO | VIRTIO_BLK_F_FLUSH)) return VBLK_E_DEVICE;
    if (vb->dev.device_id != VIRTIO_ID_BLOCK) { caldera_virtio_reset(&vb->dev); return VBLK_E_DEVICE; }
    vb->read_only = (vb->dev.features & VIRTIO_BLK_F_RO) != 0;
    vb->can_flush = (vb->dev.features & VIRTIO_BLK_F_FLUSH) != 0;
    /* The capacity is two 32-bit config reads; retry if the device changed it between them. */
    UINT32 gen;
    do {
        gen = rd(vb, VIRTIO_REG_CONFIG_GENERATION);
        vb->capacity = (UINT64)rd(vb, VIRTIO_REG_CONFIG) | (UINT64)rd(vb, VIRTIO_REG_CONFIG + 4) << 32;
    } while (gen != rd(vb, VIRTIO_REG_CONFIG_GENERATION));
    vb->dma = caldera_pmm_alloc(pmm);
    if (!vb->dma || !caldera_virtq_init(&vb->queue, &vb->dev, 0, 8, pmm) || !caldera_virtio_driver_ok(&vb->dev)) {
        if (vb->dma) caldera_pmm_free(pmm, vb->dma);
        vb->dma = 0;
        caldera_virtq_destroy(&vb->queue);
        caldera_virtio_reset(&vb->dev);
        return VBLK_E_DEVICE;
    }
    return VBLK_OK;
}

void caldera_vblk_shutdown(caldera_vblk *vb) {
    if (!vb || !vb->pmm || !vb->dma) return;
    caldera_virtio_reset(&vb->dev);                  /* the device stops using every buffer before we free it */
    caldera_virtq_destroy(&vb->queue);
    caldera_pmm_free(vb->pmm, vb->dma);
    vb->dma = 0;
    vb->broken = 1;
}

int caldera_vblk_raw(caldera_vblk *vb, UINT32 type, UINT64 sector, void *buffer, UINT32 bytes) {
    if (!vb || !vb->dma) return VBLK_E_ARG;
    if (type != REQ_IN && type != REQ_OUT && type != REQ_FLUSH) return VBLK_E_ARG;
    if (type == REQ_FLUSH ? (bytes != 0) : (!buffer || bytes == 0 || bytes % CALDERA_SECTOR)) return VBLK_E_ARG;
    if (vb->broken) return VBLK_E_DEVICE;
    if (type == REQ_OUT && vb->read_only) return VBLK_E_RO;
    if (type == REQ_FLUSH && !vb->can_flush) return VBLK_E_UNSUPPORTED;
    if (__sync_lock_test_and_set(&vb->busy, 1)) return VBLK_E_BUSY;   /* one request at a time */

    volatile UINT32 *hdr = (volatile UINT32 *)(UINTN)vb->dma;          /* {type, reserved, sector (64)} */
    volatile UINT8 *status = (volatile UINT8 *)(UINTN)(vb->dma + 32);
    hdr[0] = type; hdr[1] = 0; hdr[2] = (UINT32)sector; hdr[3] = (UINT32)(sector >> 32);
    *status = 0xFF;                                                    /* anything but a valid status until the device writes one */
    caldera_virtq_seg segs[3];
    UINT32 n = 0;
    segs[n++] = (caldera_virtq_seg){ vb->dma, 16, 0 };
    if (type != REQ_FLUSH) segs[n++] = (caldera_virtq_seg){ (UINT64)(UINTN)buffer, bytes, type == REQ_IN };
    segs[n++] = (caldera_virtq_seg){ vb->dma + 32, 1, 1 };
    int result = VBLK_OK;
    if (caldera_virtq_add(&vb->queue, segs, n) < 0) { result = VBLK_E_DEVICE; goto done; }
    caldera_virtq_kick(&vb->queue);
    UINT32 head, written;
    UINT64 spins = 0;
    for (;;) {
        /* Check and wait as one step with IRQs masked, so a completion interrupt cannot slip in between. */
        caldera_irq_flags irq = caldera_irq_save();
        int got = caldera_virtq_poll(&vb->queue, &head, &written), keep = 1;
        if (!got) {
            ++spins;
            if (vb->wait) { ++vb->waits; keep = vb->wait(vb->wait_ctx, spins); }
            else keep = spins <= vb->spin_limit;
        }
        caldera_irq_restore(irq);
        if (got) {
            if (!vb->wait) caldera_virtio_ack_interrupt(&vb->dev);   /* polling: drop the device's interrupt line so a later interrupt-driven request sees a fresh edge */
            break;
        }
        if (!keep) { vb->broken = 1; result = VBLK_E_TIMEOUT; goto done; } /* the buffers are not ours again */
    }
    ++vb->requests;
    UINT8 st = *status;
    result = st == STATUS_OK ? VBLK_OK : st == STATUS_UNSUPP ? VBLK_E_UNSUPPORTED : VBLK_E_IO;
    if (result != VBLK_OK) ++vb->errors;
done:
    __sync_lock_release(&vb->busy);
    return result;
}

static int transfer(caldera_vblk *vb, UINT32 type, UINT64 sector, UINT32 count, UINT8 *buffer) {
    if (!vb || !vb->dma || !buffer || count == 0) return VBLK_E_ARG;
    if (sector >= vb->capacity || count > vb->capacity - sector) return VBLK_E_RANGE;
    while (count) {
        UINT32 n = count < CALDERA_VBLK_CHUNK_SECTORS ? count : CALDERA_VBLK_CHUNK_SECTORS;
        int r = caldera_vblk_raw(vb, type, sector, buffer, n * CALDERA_SECTOR);
        if (r != VBLK_OK) return r;
        sector += n; count -= n; buffer += (UINT64)n * CALDERA_SECTOR;
    }
    return VBLK_OK;
}

int caldera_vblk_read(caldera_vblk *vb, UINT64 sector, UINT32 count, void *buffer) { return transfer(vb, REQ_IN, sector, count, buffer); }

int caldera_vblk_write(caldera_vblk *vb, UINT64 sector, UINT32 count, const void *buffer) {
    if (vb && vb->read_only) return VBLK_E_RO;
    return transfer(vb, REQ_OUT, sector, count, (UINT8 *)(UINTN)buffer);
}

int caldera_vblk_flush(caldera_vblk *vb) {
    if (vb && vb->read_only) return VBLK_OK;          /* nothing can be dirty */
    return caldera_vblk_raw(vb, REQ_FLUSH, 0, 0, 0);
}
