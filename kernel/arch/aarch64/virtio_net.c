#include "virtio_net.h"

static UINT32 rd(const caldera_vnet *vn, UINT32 reg) { return vn->dev.ops->read(vn->dev.ctx, reg); }

static UINT64 rx_buf(const caldera_vnet *vn, UINT32 i) { return vn->rx_pool + (UINT64)i * CALDERA_VNET_BUFFER_BYTES; }
static UINT64 tx_buf(const caldera_vnet *vn, UINT32 i) { return vn->tx_pool + (UINT64)i * CALDERA_VNET_BUFFER_BYTES; }

static int post_rx(caldera_vnet *vn, UINT32 buffer) {
    caldera_virtq_seg seg = { rx_buf(vn, buffer), CALDERA_VNET_BUFFER_BYTES, 1 };
    int head = caldera_virtq_add(&vn->rx, &seg, 1);
    if (head < 0) return 0;
    vn->rx_buffer_of[head] = (UINT16)buffer;
    return 1;
}

int caldera_vnet_init(caldera_vnet *vn, const caldera_virtio_ops *ops, void *ctx, caldera_pmm *pmm) {
    if (!vn || !ops || !pmm) return VNET_E_ARG;
    UINT8 *z = (UINT8 *)vn;
    for (UINT64 i = 0; i < sizeof *vn; ++i) z[i] = 0;
    vn->pmm = pmm;
    if (!caldera_virtio_begin(&vn->dev, ops, ctx, VIRTIO_NET_F_MAC)) return VNET_E_DEVICE;
    if (vn->dev.device_id != VIRTIO_ID_NET) { caldera_virtio_reset(&vn->dev); return VNET_E_DEVICE; }
    if (vn->dev.features & VIRTIO_NET_F_MAC) {
        UINT32 lo = rd(vn, VIRTIO_REG_CONFIG), hi = rd(vn, VIRTIO_REG_CONFIG + 4);
        for (int i = 0; i < 4; ++i) vn->mac[i] = (UINT8)(lo >> (8 * i));
        vn->mac[4] = (UINT8)hi; vn->mac[5] = (UINT8)(hi >> 8);
        vn->mac_from_device = 1;
    } else {                                              /* no address offered: a locally administered one */
        static const UINT8 fallback[6] = { 0x02, 0xCA, 0x1D, 0x00, 0x00, 0x01 };
        for (int i = 0; i < 6; ++i) vn->mac[i] = fallback[i];
    }
    vn->pool_pages = (UINT64)CALDERA_VNET_BUFFERS * 2 * CALDERA_VNET_BUFFER_BYTES / CALDERA_PAGE_SIZE;
    vn->rx_pool = caldera_pmm_alloc_contiguous(pmm, vn->pool_pages);
    int ok = vn->rx_pool != 0;
    vn->tx_pool = vn->rx_pool + (UINT64)CALDERA_VNET_BUFFERS * CALDERA_VNET_BUFFER_BYTES;
    ok = ok && caldera_virtq_init(&vn->rx, &vn->dev, 0, CALDERA_VNET_BUFFERS, pmm);
    ok = ok && caldera_virtq_init(&vn->tx, &vn->dev, 1, CALDERA_VNET_BUFFERS, pmm);
    ok = ok && vn->rx.size <= CALDERA_VNET_BUFFERS * 2u && vn->tx.size <= CALDERA_VNET_BUFFERS * 2u;
    for (UINT32 i = 0; ok && i < vn->rx.size; ++i) ok = post_rx(vn, i);       /* hand every receive buffer to the device */
    for (UINT32 i = 0; i < vn->tx.size && i < CALDERA_VNET_BUFFERS; ++i) vn->tx_free[vn->tx_free_count++] = (UINT16)i;
    if (ok) { caldera_virtq_kick(&vn->rx); ok = caldera_virtio_driver_ok(&vn->dev); }
    if (!ok) {
        caldera_virtio_reset(&vn->dev);
        caldera_virtq_destroy(&vn->rx); caldera_virtq_destroy(&vn->tx);
        if (vn->rx_pool) caldera_pmm_free_range(pmm, vn->rx_pool, vn->pool_pages);
        vn->rx_pool = 0;
        return VNET_E_DEVICE;
    }
    return VNET_OK;
}

void caldera_vnet_shutdown(caldera_vnet *vn) {
    if (!vn || !vn->pmm || !vn->rx_pool) return;
    caldera_virtio_reset(&vn->dev);                       /* the device stops touching every buffer first */
    caldera_virtq_destroy(&vn->rx);
    caldera_virtq_destroy(&vn->tx);
    caldera_pmm_free_range(vn->pmm, vn->rx_pool, vn->pool_pages);
    vn->rx_pool = 0;
}

static void reclaim_tx(caldera_vnet *vn) {
    UINT32 head, written;
    while (caldera_virtq_poll(&vn->tx, &head, &written)) {
        if (vn->tx_free_count < CALDERA_VNET_BUFFERS) vn->tx_free[vn->tx_free_count++] = vn->tx_buffer_of[head];
    }
}

int caldera_vnet_send(caldera_vnet *vn, const UINT8 *frame, UINT32 length) {
    if (!vn || !vn->rx_pool || !frame) return VNET_E_ARG;
    if (length < 14 || length > CALDERA_VNET_FRAME_MAX) return VNET_E_SIZE;
    reclaim_tx(vn);
    if (vn->tx_free_count == 0) { ++vn->tx_dropped; return VNET_E_FULL; }
    UINT16 b = vn->tx_free[vn->tx_free_count - 1];
    volatile UINT8 *p = (volatile UINT8 *)(UINTN)tx_buf(vn, b);
    for (UINT32 i = 0; i < VIRTIO_NET_HDR_BYTES; ++i) p[i] = 0;                 /* no checksum or segmentation offload */
    for (UINT32 i = 0; i < length; ++i) p[VIRTIO_NET_HDR_BYTES + i] = frame[i];
    caldera_virtq_seg seg = { tx_buf(vn, b), VIRTIO_NET_HDR_BYTES + length, 0 };
    int head = caldera_virtq_add(&vn->tx, &seg, 1);
    if (head < 0) { ++vn->tx_dropped; return VNET_E_FULL; }
    --vn->tx_free_count;
    vn->tx_buffer_of[head] = b;
    caldera_virtq_kick(&vn->tx);
    ++vn->tx_frames;
    return VNET_OK;
}

int caldera_vnet_recv(caldera_vnet *vn, UINT8 *frame, UINT32 capacity, UINT32 *length) {
    if (!vn || !vn->rx_pool || !frame || !length) return 0;
    UINT32 head, written;
    for (;;) {
        if (!caldera_virtq_poll(&vn->rx, &head, &written)) return 0;
        UINT32 b = vn->rx_buffer_of[head], flen = written > VIRTIO_NET_HDR_BYTES ? written - VIRTIO_NET_HDR_BYTES : 0;
        int deliver = flen >= 14 && flen <= capacity && written <= CALDERA_VNET_BUFFER_BYTES;
        if (deliver) {
            const volatile UINT8 *p = (const volatile UINT8 *)(UINTN)rx_buf(vn, b);
            for (UINT32 i = 0; i < flen; ++i) frame[i] = p[VIRTIO_NET_HDR_BYTES + i];
            *length = flen;
            ++vn->rx_frames;
        } else ++vn->rx_dropped;
        if (post_rx(vn, b)) caldera_virtq_kick(&vn->rx);                       /* give the buffer back at once */
        if (deliver) return 1;
    }
}
