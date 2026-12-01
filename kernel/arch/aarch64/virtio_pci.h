#ifndef CALDERA_ARM64_VIRTIO_PCI_H
#define CALDERA_ARM64_VIRTIO_PCI_H
#include "virtio.h"
#include "pci.h"
/* virtio 1.x over PCI ("modern" devices: vendor 0x1af4, device 0x1040 + type). The existing drivers (virtio-blk, net, rng) speak MMIO-style register
 * offsets through caldera_virtio_ops; this transport translates those offsets to the PCI capability layout (common configuration, notifications,
 * ISR, device configuration), so the same drivers work unchanged on PCI. */
typedef struct {
    volatile UINT8 *common, *notify, *isr, *device;
    UINT32 notify_mult; UINT16 device_id, qsel;
    caldera_pci_dev pdev; int msix_on;       /* msix_on: MSI-X is enabled with vector 0 for the configuration and every queue */
} caldera_vpci;
/* Parse the vendor capabilities, enable the device and map its BARs. 1 on success. */
int caldera_vpci_attach(const caldera_pci_dev *d, caldera_vpci *t);
/* Message-signalled interrupts: program MSI-X vector 0 of the device to write `data` (an SPI number) to `doorbell` (a GICv2m frame's SETSPI register, frame + 0x40), unmask it and enable MSI-X. After this the
 * device raises that SPI instead of the legacy line, and the ISR status register is no longer set (a handler just wakes whoever waits). 1 on success, 0 if the device has no MSI-X capability or its table is out of reach. */
int caldera_vpci_enable_msix(caldera_vpci *t, UINT64 doorbell, UINT32 data);
extern const caldera_virtio_ops CALDERA_VPCI_OPS;                         /* pass the caldera_vpci as ctx */
#endif
