#include "virtio_bus.h"
#include "virtio_pci.h"
#define MMIO_BASE 0x0a000000ULL
#define MMIO_STRIDE 0x200ULL
#define MMIO_SLOTS 32u
#define MAX_PCI 24u
typedef struct { volatile UINT8 *base; } mmio_ctx;
static UINT32 m_read(void *ctx, UINT32 off) { return *(volatile UINT32 *)(((mmio_ctx *)ctx)->base + off); }
static void m_write(void *ctx, UINT32 off, UINT32 v) { *(volatile UINT32 *)(((mmio_ctx *)ctx)->base + off) = v; }
static const caldera_virtio_ops MMIO_OPS = { m_read, m_write };
static mmio_ctx mm[MMIO_SLOTS];
static caldera_vpci vp[MAX_PCI]; static UINT8 vp_state[MAX_PCI];                      /* 0 not looked at, 1 attached, 2 not a usable virtio device */
static UINT32 claimed[4]; static unsigned nclaimed;                                         /* PCI functions another driver owns (bus<<16 | dev<<8 | fn) */
void caldera_vbus_claim_pci(UINT8 bus, UINT8 dev, UINT8 fn) { if (nclaimed < 4) claimed[nclaimed++] = (UINT32)bus << 16 | (UINT32)dev << 8 | fn; }
static int is_claimed(const caldera_pci_dev *d) { UINT32 k = (UINT32)d->bus << 16 | (UINT32)d->dev << 8 | d->fn; for (unsigned i = 0; i < nclaimed; ++i) if (claimed[i] == k) return 1; return 0; }
int caldera_vbus_get(unsigned index, caldera_vbus_dev *out) {
    unsigned seen = 0;
    for (unsigned s = 0; s < MMIO_SLOTS; ++s) {
        mm[s].base = (volatile UINT8 *)(UINTN)(MMIO_BASE + s * MMIO_STRIDE);
        UINT32 id = 0, vendor = 0;
        int p = caldera_virtio_probe(&MMIO_OPS, &mm[s], &id, &vendor);
        if (p == 0) continue;                                                                          /* nothing in this slot */
        if (seen++ == index) { out->ops = &MMIO_OPS; out->ctx = &mm[s]; out->pci = 0; out->slot = s; out->type = p < 0 ? CALDERA_VBUS_UNSUPPORTED : id; return 1; }
    }
    for (unsigned i = 0, n = caldera_pci_count(); i < n && i < MAX_PCI; ++i) {
        if (vp_state[i] == 2) continue;
        caldera_pci_dev d;
        if (!caldera_pci_get(i, &d)) { vp_state[i] = 2; continue; }
        if (is_claimed(&d)) continue;                                                                  /* e.g. the EFI System Partition's disk: its driver is live, nobody else may reset it */
        if (!vp_state[i]) { vp_state[i] = caldera_vpci_attach(&d, &vp[i]) ? 1 : 2; if (vp_state[i] == 2) continue; }
        if (seen++ == index) { out->ops = &CALDERA_VPCI_OPS; out->ctx = &vp[i]; out->pci = 1; out->slot = i; out->type = vp[i].device_id; return 1; }
    }
    return 0;
}
unsigned caldera_vbus_count(void) { caldera_vbus_dev d; unsigned n = 0; while (caldera_vbus_get(n, &d)) ++n; return n; }
int caldera_vbus_find(UINT32 type, unsigned nth, caldera_vbus_dev *out) {
    caldera_vbus_dev d;
    for (unsigned i = 0; caldera_vbus_get(i, &d); ++i) if (d.type == type && nth-- == 0) { *out = d; return 1; }
    return 0;
}
