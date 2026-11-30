#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/arch/aarch64/virtio_net.h"

/* A software virtio-net device: captures what the driver transmits and injects frames into its receive buffers. */
typedef struct {
    UINT32 version, device_id; UINT64 features, drv_features;
    UINT32 status, dev_sel, drv_sel, qsel;
    struct { UINT32 max, num, ready; UINT64 desc, avail, used; UINT16 last_avail, used_idx; } q[2];
    UINT8 mac[6]; int refuse_features;
    UINT8 captured[64][1600]; UINT32 captured_len[64]; int captured_n;
    UINT64 protocol_errors, rx_overrun; int hang_tx;
} fake_t;

static UINT32 f_read(void *c, UINT32 off) {
    fake_t *f = c;
    switch (off) {
    case VIRTIO_REG_MAGIC: return VIRTIO_MMIO_MAGIC;
    case VIRTIO_REG_VERSION: return f->version;
    case VIRTIO_REG_DEVICE_ID: return f->device_id;
    case VIRTIO_REG_DEVICE_FEATURES: return (UINT32)(f->dev_sel ? f->features >> 32 : f->features);
    case VIRTIO_REG_QUEUE_NUM_MAX: return f->qsel < 2 ? f->q[f->qsel].max : 0;
    case VIRTIO_REG_QUEUE_READY: return f->qsel < 2 ? f->q[f->qsel].ready : 0;
    case VIRTIO_REG_STATUS: return f->status;
    case VIRTIO_REG_CONFIG: return f->mac[0] | f->mac[1] << 8 | f->mac[2] << 16 | (UINT32)f->mac[3] << 24;
    case VIRTIO_REG_CONFIG + 4: return f->mac[4] | f->mac[5] << 8;
    default: return 0;
    }
}

static void desc_read(fake_t *f, int qi, UINT16 idx, UINT64 *addr, UINT32 *len, UINT16 *flags) {
    UINT8 *d = (UINT8 *)(UINTN)(f->q[qi].desc + 16u * idx);
    memcpy(addr, d, 8); memcpy(len, d + 8, 4); memcpy(flags, d + 12, 2);
}
static void complete(fake_t *f, int qi, UINT16 head, UINT32 written) {
    UINT8 *used = (UINT8 *)(UINTN)f->q[qi].used;
    UINT16 u = f->q[qi].used_idx;
    UINT32 id = head; memcpy(used + 4 + 8u * (u % f->q[qi].num), &id, 4); memcpy(used + 8 + 8u * (u % f->q[qi].num), &written, 4);
    __sync_synchronize();
    f->q[qi].used_idx = (UINT16)(u + 1);
    memcpy(used + 2, &f->q[qi].used_idx, 2);
}

static void process_tx(fake_t *f) {
    if (f->hang_tx) return;                                   /* the device is stuck: nothing completes */
    UINT16 aidx; memcpy(&aidx, (UINT8 *)(UINTN)(f->q[1].avail + 2), 2);
    while (f->q[1].last_avail != aidx) {
        UINT16 head; memcpy(&head, (UINT8 *)(UINTN)(f->q[1].avail + 4 + 2u * (f->q[1].last_avail % f->q[1].num)), 2);
        ++f->q[1].last_avail;
        UINT64 addr; UINT32 len; UINT16 flags;
        desc_read(f, 1, head, &addr, &len, &flags);
        if ((flags & (VIRTIO_DESC_F_NEXT | VIRTIO_DESC_F_WRITE)) || len < 12 + 14 || len > 12 + 1514) ++f->protocol_errors;
        else {
            UINT8 *p = (UINT8 *)(UINTN)addr;
            for (int i = 0; i < 12; ++i) if (p[i]) ++f->protocol_errors;                 /* the header must be all zero: no offloads were negotiated */
            if (f->captured_n < 64) { memcpy(f->captured[f->captured_n], p + 12, len - 12); f->captured_len[f->captured_n++] = len - 12; }
        }
        complete(f, 1, head, 0);
    }
}

static void f_write(void *c, UINT32 off, UINT32 v) {
    fake_t *f = c;
    switch (off) {
    case VIRTIO_REG_DEVICE_FEATURES_SEL: f->dev_sel = v; break;
    case VIRTIO_REG_DRIVER_FEATURES_SEL: f->drv_sel = v; break;
    case VIRTIO_REG_DRIVER_FEATURES: if (f->drv_sel) f->drv_features = (f->drv_features & 0xFFFFFFFFull) | (UINT64)v << 32; else f->drv_features = (f->drv_features & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_SEL: f->qsel = v; break;
    case VIRTIO_REG_QUEUE_NUM: if (f->qsel < 2) f->q[f->qsel].num = v; break;
    case VIRTIO_REG_QUEUE_READY: if (f->qsel < 2) f->q[f->qsel].ready = v; break;
    case VIRTIO_REG_QUEUE_DESC_LOW: f->q[f->qsel].desc = (f->q[f->qsel].desc & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_DESC_HIGH: f->q[f->qsel].desc = (f->q[f->qsel].desc & 0xFFFFFFFFull) | (UINT64)v << 32; break;
    case VIRTIO_REG_QUEUE_DRIVER_LOW: f->q[f->qsel].avail = (f->q[f->qsel].avail & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_DRIVER_HIGH: f->q[f->qsel].avail = (f->q[f->qsel].avail & 0xFFFFFFFFull) | (UINT64)v << 32; break;
    case VIRTIO_REG_QUEUE_DEVICE_LOW: f->q[f->qsel].used = (f->q[f->qsel].used & ~0xFFFFFFFFull) | v; break;
    case VIRTIO_REG_QUEUE_DEVICE_HIGH: f->q[f->qsel].used = (f->q[f->qsel].used & 0xFFFFFFFFull) | (UINT64)v << 32; break;
    case VIRTIO_REG_STATUS:
        if (v == 0) { f->status = 0; f->q[0].ready = f->q[1].ready = 0; f->q[0].last_avail = f->q[1].last_avail = 0; f->q[0].used_idx = f->q[1].used_idx = 0; break; }
        if ((v & VIRTIO_STATUS_FEATURES_OK) && (f->refuse_features || !(f->drv_features & VIRTIO_F_VERSION_1) || (f->drv_features & ~f->features))) v &= ~VIRTIO_STATUS_FEATURES_OK;
        f->status = v; break;
    case VIRTIO_REG_QUEUE_NOTIFY: if (v == 1 && f->q[1].ready) process_tx(f); break;
    default: break;
    }
}
static const caldera_virtio_ops OPS = { f_read, f_write };

/* Deliver a frame into the next receive buffer the driver gave us; 0 if it has none left. */
static int inject(fake_t *f, const UINT8 *frame, UINT32 len, UINT32 hdr_extra_len) {
    UINT16 aidx; memcpy(&aidx, (UINT8 *)(UINTN)(f->q[0].avail + 2), 2);
    if (f->q[0].last_avail == aidx) { ++f->rx_overrun; return 0; }
    UINT16 head; memcpy(&head, (UINT8 *)(UINTN)(f->q[0].avail + 4 + 2u * (f->q[0].last_avail % f->q[0].num)), 2);
    ++f->q[0].last_avail;
    UINT64 addr; UINT32 dlen; UINT16 flags;
    desc_read(f, 0, head, &addr, &dlen, &flags);
    if (!(flags & VIRTIO_DESC_F_WRITE) || (flags & VIRTIO_DESC_F_NEXT) || dlen != CALDERA_VNET_BUFFER_BYTES) ++f->protocol_errors;
    UINT8 *p = (UINT8 *)(UINTN)addr;
    memset(p, 0, 12); memcpy(p + 12, frame, len);
    complete(f, 0, head, 12 + len + hdr_extra_len);
    return 1;
}

#define PAGES 200ULL
static char *mem; static caldera_pmm pmm;

int main(void) {
    mem = aligned_alloc(4096, PAGES * 4096);
    UINT64 base = (UINT64)(UINTN)mem;
    assert(caldera_pmm_init(&pmm, base, base + PAGES * 4096));
    UINT64 free0 = caldera_pmm_free_count(&pmm);
    fake_t *f = calloc(1, sizeof *f);
    caldera_vnet vn;
    const UINT8 mac[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };

    /* init failures leave nothing allocated */
    f->version = 2; f->device_id = VIRTIO_ID_NET; f->features = VIRTIO_F_VERSION_1 | VIRTIO_NET_F_MAC; memcpy(f->mac, mac, 6);
    f->q[0].max = f->q[1].max = 256;
    assert(caldera_vnet_init(0, &OPS, f, &pmm) == VNET_E_ARG && caldera_vnet_init(&vn, 0, f, &pmm) == VNET_E_ARG && caldera_vnet_init(&vn, &OPS, f, 0) == VNET_E_ARG);
    f->device_id = VIRTIO_ID_BLOCK; assert(caldera_vnet_init(&vn, &OPS, f, &pmm) == VNET_E_DEVICE && f->status == 0);
    f->device_id = VIRTIO_ID_NET; f->features = VIRTIO_NET_F_MAC; assert(caldera_vnet_init(&vn, &OPS, f, &pmm) == VNET_E_DEVICE);   /* no VERSION_1 */
    f->features = VIRTIO_F_VERSION_1 | VIRTIO_NET_F_MAC; f->q[1].max = 0; assert(caldera_vnet_init(&vn, &OPS, f, &pmm) == VNET_E_DEVICE);   /* no transmit queue */
    f->q[1].max = 256; f->q[0].max = 8; assert(caldera_vnet_init(&vn, &OPS, f, &pmm) == VNET_OK); caldera_vnet_shutdown(&vn);      /* a small queue still works */
    memset(&f->q, 0, sizeof f->q); f->q[0].max = f->q[1].max = 256;
    assert(caldera_pmm_free_count(&pmm) == free0);

    /* a device that offers a MAC: it is read from config space; one that does not gets a fallback address */
    assert(caldera_vnet_init(&vn, &OPS, f, &pmm) == VNET_OK && !memcmp(vn.mac, mac, 6) && vn.mac_from_device);
    assert(vn.rx.size == 16 && vn.tx.size == 16 && (f->status & VIRTIO_STATUS_DRIVER_OK));
    assert(vn.rx.free_count == 0 && vn.tx.free_count == 16);                       /* every receive buffer is with the device */
    assert(f->drv_features == (VIRTIO_F_VERSION_1 | VIRTIO_NET_F_MAC));
    caldera_vnet_shutdown(&vn);
    memset(&f->q, 0, sizeof f->q); f->q[0].max = f->q[1].max = 256;
    f->features = VIRTIO_F_VERSION_1;
    assert(caldera_vnet_init(&vn, &OPS, f, &pmm) == VNET_OK && !vn.mac_from_device && vn.mac[0] == 0x02 && (vn.mac[0] & 1) == 0);
    caldera_vnet_shutdown(&vn);
    memset(&f->q, 0, sizeof f->q); f->q[0].max = f->q[1].max = 256; f->features = VIRTIO_F_VERSION_1 | VIRTIO_NET_F_MAC;
    assert(caldera_vnet_init(&vn, &OPS, f, &pmm) == VNET_OK);

    /* transmit: header and frame arrive intact, the limits are enforced, buffers are recycled */
    UINT8 frame[1600], out[1600];
    for (int i = 0; i < 1600; ++i) frame[i] = (UINT8)(i * 13 + 1);
    assert(caldera_vnet_send(&vn, frame, 60) == VNET_OK && f->captured_n == 1 && f->captured_len[0] == 60 && !memcmp(f->captured[0], frame, 60));
    assert(caldera_vnet_send(&vn, frame, 1514) == VNET_OK && f->captured_len[1] == 1514 && !memcmp(f->captured[1], frame, 1514));
    assert(caldera_vnet_send(&vn, frame, 13) == VNET_E_SIZE && caldera_vnet_send(&vn, frame, 1515) == VNET_E_SIZE && caldera_vnet_send(&vn, frame, 0) == VNET_E_SIZE);
    assert(caldera_vnet_send(&vn, 0, 60) == VNET_E_ARG && caldera_vnet_send(0, frame, 60) == VNET_E_ARG);
    for (int i = 0; i < 1000; ++i) assert(caldera_vnet_send(&vn, frame, 60 + i % 1000) == VNET_OK);   /* far more than 16: buffers are reclaimed */
    assert(f->protocol_errors == 0 && vn.tx_frames == 1002 && vn.tx_dropped == 0);   /* 2 + 1000 */
    /* a device that stops completing: the 17th frame is refused, not lost silently or corrupting */
    f->hang_tx = 1;
    for (int i = 0; i < 16; ++i) assert(caldera_vnet_send(&vn, frame, 60) == VNET_OK);
    assert(caldera_vnet_send(&vn, frame, 60) == VNET_E_FULL && vn.tx_dropped == 1);                // all 16 buffers are with the device
    assert(caldera_vnet_send(&vn, frame, 60) == VNET_E_FULL && vn.tx_dropped == 2);
    f->hang_tx = 0; process_tx(f);                                                                 // the device catches up
    assert(caldera_vnet_send(&vn, frame, 60) == VNET_OK && vn.tx_free_count == 15);                // buffers came back
    for (int i = 0; i < 40; ++i) assert(caldera_vnet_send(&vn, frame, 60) == VNET_OK);
    assert(f->protocol_errors == 0);

    /* receive: frames come out whole, the buffer goes back, indices wrap */
    UINT32 len = 0;
    assert(caldera_vnet_recv(&vn, out, sizeof out, &len) == 0);                                    /* nothing yet */
    assert(inject(f, frame, 100, 0) && caldera_vnet_recv(&vn, out, sizeof out, &len) == 1 && len == 100 && !memcmp(out, frame, 100));
    for (int i = 0; i < 70000; ++i) {                                                              /* far past 16 buffers and the 16-bit index */
        UINT32 n = 14 + (UINT32)(i % 1500);
        frame[0] = (UINT8)i;
        assert(inject(f, frame, n, 0));
        assert(caldera_vnet_recv(&vn, out, sizeof out, &len) == 1 && len == n && !memcmp(out, frame, n));
    }
    assert(f->rx_overrun == 0 && f->protocol_errors == 0 && vn.rx.free_count == 0);                // all buffers were returned each time
    /* a burst fills every buffer; draining returns them all */
    for (int i = 0; i < 16; ++i) assert(inject(f, frame, 60, 0));
    assert(!inject(f, frame, 60, 0) && f->rx_overrun == 1);                                        /* the 17th has nowhere to go */
    int got = 0; while (caldera_vnet_recv(&vn, out, sizeof out, &len)) ++got;
    assert(got == 16 && inject(f, frame, 60, 0));
    caldera_vnet_recv(&vn, out, sizeof out, &len);
    /* bad frames are counted and dropped without losing the buffer */
    UINT64 dropped0 = vn.rx_dropped;
    assert(inject(f, frame, 5, 0));                                                                // shorter than an Ethernet header
    assert(inject(f, frame, 1500, 0));
    assert(caldera_vnet_recv(&vn, out, 100, &len) == 0 && vn.rx_dropped == dropped0 + 2);         // too big for the caller's buffer
    for (int i = 0; i < 100; ++i) { assert(inject(f, frame, 60, 0)); assert(caldera_vnet_recv(&vn, out, sizeof out, &len) == 1); }   // buffers survived
    assert(caldera_vnet_recv(&vn, 0, 10, &len) == 0 && caldera_vnet_recv(&vn, out, 10, 0) == 0 && caldera_vnet_recv(0, out, 10, &len) == 0);

    caldera_vnet_shutdown(&vn);
    assert(f->status == 0 && caldera_pmm_free_count(&pmm) == free0);
    assert(caldera_vnet_send(&vn, frame, 60) == VNET_E_ARG);                                       /* unusable after shutdown */
    caldera_vnet_shutdown(&vn);
    assert(caldera_pmm_free_count(&pmm) == free0);
    free(f); free(mem);
    puts("virtio-net driver tests passed");
    return 0;
}
