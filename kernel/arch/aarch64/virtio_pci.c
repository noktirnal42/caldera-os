#include "virtio_pci.h"

static volatile UINT8 *bar_ptr(const caldera_pci_dev *d, UINT32 bar, UINT32 off) {
    UINT64 base = caldera_pci_bar(d, bar, 0);
    return base ? (volatile UINT8 *)(UINTN)(base + off) : 0;
}

int caldera_vpci_attach(const caldera_pci_dev *d, caldera_vpci *t) {
    UINT8 *z = (UINT8 *)t; for (UINT64 i = 0; i < sizeof *t; ++i) z[i] = 0;
    if (d->vendor != 0x1af4 || d->device < 0x1040 || d->device > 0x107f) return 0;          /* modern devices only */
    t->device_id = (UINT16)(d->device - 0x1040);
    for (UINT32 cap = caldera_pci_cap_next(d, 0, 0x09); cap; cap = caldera_pci_cap_next(d, cap, 0x09)) {
        UINT32 w0 = caldera_pci_cfg_read(d, cap), w1 = caldera_pci_cfg_read(d, cap + 4), w2 = caldera_pci_cfg_read(d, cap + 8);
        UINT32 type = (w0 >> 24) & 0xFF, bar = w1 & 0xFF, offset = w2;
        if (type == 1) t->common = bar_ptr(d, bar, offset);
        else if (type == 2) { t->notify = bar_ptr(d, bar, offset); t->notify_mult = caldera_pci_cfg_read(d, cap + 16); }
        else if (type == 3) t->isr = bar_ptr(d, bar, offset);
        else if (type == 4) t->device = bar_ptr(d, bar, offset);
    }
    if (!t->common || !t->notify || !t->isr) return 0;
    t->pdev = *d;
    caldera_pci_enable(d);
    return 1;
}

int caldera_vpci_enable_msix(caldera_vpci *t, UINT64 doorbell, UINT32 data) {
    const caldera_pci_dev *d = &t->pdev;
    UINT32 cap = caldera_pci_cap_next(d, 0, 0x11); if (!cap) return 0;                                     /* MSI-X capability */
    UINT32 ctl = caldera_pci_cfg_read(d, cap), tab = caldera_pci_cfg_read(d, cap + 4);
    UINT32 bir = tab & 7, off = tab & ~7u; UINT64 size = 0, base = caldera_pci_bar(d, bir, &size);
    if (!base || off + 16 > size) return 0;
    volatile UINT32 *e = (volatile UINT32 *)(UINTN)(base + off);                                           /* table entry 0: address low/high, data, vector control */
    e[3] = 1;                                                                                               /* masked while it is written */
    e[0] = (UINT32)doorbell; e[1] = (UINT32)(doorbell >> 32); e[2] = data;
    __asm__ volatile("dmb sy" ::: "memory");
    e[3] = 0;                                                                                               /* unmasked */
    caldera_pci_cfg_write(d, cap, (ctl & 0xFFFFu) | ((((ctl >> 16) | (1u << 15)) & ~(1u << 14)) << 16));    /* message control: MSI-X enable (bit 15) set, function mask (bit 14) clear */
    t->msix_on = 1; return 1;
}

static volatile UINT32 *c32(const caldera_vpci *t, UINT32 o) { return (volatile UINT32 *)(t->common + o); }
static volatile UINT16 *c16(const caldera_vpci *t, UINT32 o) { return (volatile UINT16 *)(t->common + o); }

static UINT32 vp_read(void *ctx, UINT32 off) {
    caldera_vpci *t = ctx;
    switch (off) {
    case VIRTIO_REG_MAGIC: return VIRTIO_MMIO_MAGIC;
    case VIRTIO_REG_VERSION: return 2;
    case VIRTIO_REG_DEVICE_ID: return t->device_id;
    case VIRTIO_REG_VENDOR_ID: return 0x554d4551;
    case VIRTIO_REG_DEVICE_FEATURES: return *c32(t, 0x04);
    case VIRTIO_REG_QUEUE_NUM_MAX: return *c16(t, 0x18);
    case VIRTIO_REG_QUEUE_READY: return *c16(t, 0x1C);
    case VIRTIO_REG_INTERRUPT_STATUS: return *(volatile UINT8 *)t->isr;                  /* reading clears it */
    case VIRTIO_REG_STATUS: return *(volatile UINT8 *)(t->common + 0x14);
    case VIRTIO_REG_CONFIG_GENERATION: return *(volatile UINT8 *)(t->common + 0x15);
    default:
        if (off >= VIRTIO_REG_CONFIG && t->device) return *(volatile UINT32 *)(t->device + (off - VIRTIO_REG_CONFIG));
        return 0;
    }
}
static void vp_write(void *ctx, UINT32 off, UINT32 v) {
    caldera_vpci *t = ctx;
    switch (off) {
    case VIRTIO_REG_DEVICE_FEATURES_SEL: *c32(t, 0x00) = v; break;
    case VIRTIO_REG_DRIVER_FEATURES: *c32(t, 0x0C) = v; break;
    case VIRTIO_REG_DRIVER_FEATURES_SEL: *c32(t, 0x08) = v; break;
    case VIRTIO_REG_QUEUE_SEL: *c16(t, 0x16) = (UINT16)v; t->qsel = (UINT16)v; break;
    case VIRTIO_REG_QUEUE_NUM: *c16(t, 0x18) = (UINT16)v; break;
    case VIRTIO_REG_QUEUE_READY:
        if (t->msix_on && v) { *c16(t, 0x10) = 0; *c16(t, 0x1A) = 0; }                                       /* the configuration and this queue use vector 0 (before the queue is enabled) */
        *c16(t, 0x1C) = (UINT16)v; break;
    case VIRTIO_REG_QUEUE_NOTIFY: {                                                       /* the doorbell address depends on the queue's notify offset */
        UINT16 prev = t->qsel; *c16(t, 0x16) = (UINT16)v; UINT32 noff = *c16(t, 0x1E); *c16(t, 0x16) = prev;
        __asm__ volatile("dmb sy" ::: "memory");
        *(volatile UINT16 *)(t->notify + (UINT64)noff * t->notify_mult) = (UINT16)v;
        break; }
    case VIRTIO_REG_INTERRUPT_ACK: break;
    case VIRTIO_REG_STATUS: *(volatile UINT8 *)(t->common + 0x14) = (UINT8)v; break;
    case VIRTIO_REG_QUEUE_DESC_LOW: *c32(t, 0x20) = v; break;     case VIRTIO_REG_QUEUE_DESC_HIGH: *c32(t, 0x24) = v; break;
    case VIRTIO_REG_QUEUE_DRIVER_LOW: *c32(t, 0x28) = v; break;   case VIRTIO_REG_QUEUE_DRIVER_HIGH: *c32(t, 0x2C) = v; break;
    case VIRTIO_REG_QUEUE_DEVICE_LOW: *c32(t, 0x30) = v; break;   case VIRTIO_REG_QUEUE_DEVICE_HIGH: *c32(t, 0x34) = v; break;
    default:
        if (off >= VIRTIO_REG_CONFIG && t->device) *(volatile UINT32 *)(t->device + (off - VIRTIO_REG_CONFIG)) = v;
        break;
    }
}
const caldera_virtio_ops CALDERA_VPCI_OPS = { vp_read, vp_write };
