#ifndef CALDERA_ARM64_VIRTIO_BUS_H
#define CALDERA_ARM64_VIRTIO_BUS_H
#include "virtio.h"
/* Where the virtio devices are, on any transport. QEMU's `virt` machine exposes them as 32 memory-mapped slots; VirtualBox and real machines expose them (when they have them at all) on PCI. The drivers
 * speak only caldera_virtio_ops, so a device found here can be handed to any of them unchanged. Devices are numbered in a fixed order: the occupied MMIO slots first, then the modern virtio PCI
 * functions in enumeration order (PCI is available once caldera_esp_init has started it from the handoff's ECAM address). The contexts live in static storage and stay valid for the kernel's lifetime. */
#define CALDERA_VBUS_UNSUPPORTED 0xFFFFFFFFu                                         /* type of a device that is there but speaks the legacy (v1) MMIO layout */
typedef struct { const caldera_virtio_ops *ops; void *ctx; int pci; unsigned slot; UINT32 type; } caldera_vbus_dev;
void caldera_vbus_claim_pci(UINT8 bus, UINT8 dev, UINT8 fn);                       /* a driver that owns a PCI function for good (the ESP disk) hides it from the discovery below */
unsigned caldera_vbus_count(void);                                               /* every virtio device present (not only supported ones) */
int caldera_vbus_get(unsigned index, caldera_vbus_dev *out);                       /* the index-th device overall; 1 if it exists */
int caldera_vbus_find(UINT32 type, unsigned nth, caldera_vbus_dev *out);          /* the nth device of that virtio type (VIRTIO_ID_*) on either transport; 1 if found */
#endif
